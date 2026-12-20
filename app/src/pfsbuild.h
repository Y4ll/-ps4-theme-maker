// Constructor de imagenes PFS (interna sin cifrar y externa firmada + cifrada) para PKG de PS4.
// Port a C++ de OpenOrbis/LibOrbisPkg (PFS/PFSBuilder.cs, PfsStructs.cs, FSTree.cs, FlatPathTable.cs, PFSCWriter.cs).
// Sin compresion: LibOrbisPkg tampoco comprime (la cabecera PFSC solo describe bloques sin comprimir).
#pragma once
#include <algorithm>
#include <map>
#include <set>
#include "pkgcrypto.h"

namespace pfs {

static inline void le16(Bytes &b, size_t o, uint16_t v) { b[o] = (uint8_t)v; b[o + 1] = (uint8_t)(v >> 8); }
static inline void le32(Bytes &b, size_t o, uint32_t v) { for (int i = 0; i < 4; i++) b[o + i] = (uint8_t)(v >> (8 * i)); }
static inline void le64(Bytes &b, size_t o, uint64_t v) { for (int i = 0; i < 8; i++) b[o + i] = (uint8_t)(v >> (8 * i)); }

struct FileIn {
    std::string path;       // ruta dentro de la imagen, sin "/" inicial, p. ej. "texture/preview.png"
    const Bytes *data;
    bool compressedFlag;    // inodo con flag "compressed" (solo pfs_image.dat del PFS externo)
    int64_t csize;          // tamano "comprimido" (0 = igual al tamano)
};

struct Dirent {
    uint32_t ino;
    int type;  // 2 archivo, 3 dir, 4 ., 5 ..
    std::string name;
    int ent() const { int e = (int)name.size() + 17; if (e % 8) e += 8 - e % 8; return e; }
};

struct Node {
    std::string name;
    Node *parent = NULL;
    bool dir = false;
    int ino = -1;
    std::vector<Dirent> dirents;
    std::vector<Node *> dirs, files;  // solo para directorios
    const Bytes *data = NULL;
    bool compressedFlag = false;
    int64_t csize = 0;
    std::string full() const { return parent ? parent->full() + "/" + name : std::string(); }
    int64_t size() const {
        if (!dir) return (int64_t)data->size();
        int64_t s = 0;
        for (size_t i = 0; i < dirents.size(); i++) s += dirents[i].ent();
        return s;
    }
};

struct Ino {
    uint32_t number = 0;
    uint16_t mode = 0x16D, nlink = 1;
    uint32_t flags = 0;
    int64_t size = 0, csize = 0, time = 0;
    uint32_t blocks = 0;
    int db[12];
    int ib[5];
    uint8_t dbsig[12][32], ibsig[5][32];
    Ino() { memset(db, 0, sizeof(db)); memset(ib, 0, sizeof(ib)); memset(dbsig, 0, sizeof(dbsig)); memset(ibsig, 0, sizeof(ibsig)); }
};

enum { M_RX = 0x16D, M_DIR = 16384, M_FILE = 32768 };
enum { F_COMPRESSED = 1, F_UNK2 = 4, F_UNK3 = 8, F_READONLY = 0x10, F_INTERNAL = 0x20000 };

struct Props {
    uint32_t blockSize = 0x10000;
    uint32_t minBlocks = 0;
    bool encrypt = false, sign = false;
    Bytes ekpfs, seed;
    int64_t fileTime = 0;
};

static const int64_t SZ_S32 = 0x2C8, SZ_D32 = 0xA8;

static inline int64_t ceildiv(int64_t a, int64_t b) { return a / b + (a % b == 0 ? 0 : 1); }

static inline uint32_t path_hash(const std::string &s) {
    uint32_t h = 0;
    for (size_t i = 0; i < s.size(); i++) { char c = s[i]; if (c >= 'a' && c <= 'z') c -= 32; h = (uint32_t)(uint8_t)c + 31 * h; }
    return h;
}

struct Sig { int64_t block, off; int size; };

struct Builder {
    Props P;
    std::vector<Ino> inodes;
    Node root;
    std::vector<Node *> pool;
    std::vector<Node *> allDirs, allFiles, allNodes;
    std::vector<Dirent> superDirents;
    int superIno = 0, fptIno = 1;
    int64_t hdrNdblock = 0, dinodeCount = 0, dinodeBlocks = 0;
    Ino inodeBlockSig;
    std::map<uint32_t, uint32_t> fpt;
    int emptyBlock = 4;
    std::vector<Sig> finalSigs, dataSigs;
    std::string err;
    Bytes seedBytes;
    uint32_t bs() const { return P.blockSize; }
    int64_t inoSize() const { return P.sign ? SZ_S32 : SZ_D32; }

    ~Builder() { for (size_t i = 0; i < pool.size(); i++) delete pool[i]; }

    Node *mk(const std::string &name, Node *parent, bool dir) {
        Node *n = new Node();
        pool.push_back(n);
        n->name = name; n->parent = parent; n->dir = dir;
        return n;
    }

    Ino makeInode(uint16_t mode, uint32_t blocks, int64_t size, int64_t csize, uint16_t nlink, uint32_t number, uint32_t flags) {
        Ino r;
        r.mode = mode; r.blocks = blocks; r.size = size; r.csize = csize; r.nlink = nlink; r.number = number;
        r.flags = P.sign ? (flags | F_UNK2 | F_UNK3) : flags;
        r.time = P.fileTime;
        return r;
    }

    // ---- arbol de ficheros ----
    bool build_tree(const std::vector<FileIn> &in) {
        root.dir = true;
        root.name = "uroot";
        std::map<std::string, Node *> dirOf;
        dirOf[""] = &root;
        // directorios ordenados por nivel como en tree() del generador: hijos por nombre
        std::vector<std::string> paths;
        for (size_t i = 0; i < in.size(); i++) paths.push_back(in[i].path);
        std::set<std::string> dirset;
        for (size_t i = 0; i < in.size(); i++) {
            const std::string &p = in[i].path;
            for (size_t k = 0; k < p.size(); k++) if (p[k] == '/') dirset.insert(p.substr(0, k));
        }
        std::vector<std::string> dirsSorted(dirset.begin(), dirset.end());  // orden ordinal: padre antes que hijo
        for (size_t i = 0; i < dirsSorted.size(); i++) {
            const std::string &d = dirsSorted[i];
            size_t sl = d.rfind('/');
            Node *par = dirOf[sl == std::string::npos ? "" : d.substr(0, sl)];
            Node *n = mk(sl == std::string::npos ? d : d.substr(sl + 1), par, true);
            par->dirs.push_back(n);
            dirOf[d] = n;
        }
        std::vector<FileIn> sorted = in;
        std::sort(sorted.begin(), sorted.end(), [](const FileIn &a, const FileIn &b) { return a.path < b.path; });
        for (size_t i = 0; i < sorted.size(); i++) {
            const std::string &p = sorted[i].path;
            size_t sl = p.rfind('/');
            if (sl != std::string::npos && p.compare(sl + 1, std::string::npos, "\x01") == 0) continue;  // marcador de directorio vacio
            Node *par = dirOf[sl == std::string::npos ? "" : p.substr(0, sl)];
            Node *n = mk(sl == std::string::npos ? p : p.substr(sl + 1), par, false);
            n->data = sorted[i].data;
            n->compressedFlag = sorted[i].compressedFlag;
            n->csize = sorted[i].csize ? sorted[i].csize : (int64_t)sorted[i].data->size();
            par->files.push_back(n);
        }
        return true;
    }
    // GetAllChildrenDirs: hijos directos y luego, para cada uno, sus descendientes
    void all_dirs(Node *d, std::vector<Node *> &out) {
        for (size_t i = 0; i < d->dirs.size(); i++) out.push_back(d->dirs[i]);
        for (size_t i = 0; i < d->dirs.size(); i++) all_dirs(d->dirs[i], out);
    }

    // ---- preparacion (Setup) ----
    bool setup(const std::vector<FileIn> &in) {
        build_tree(in);
        std::vector<Node *> dirs;
        all_dirs(&root, dirs);
        allDirs = dirs;
        allFiles.clear();
        for (size_t i = 0; i < root.files.size(); i++) allFiles.push_back(root.files[i]);
        for (size_t i = 0; i < dirs.size(); i++) for (size_t j = 0; j < dirs[i]->files.size(); j++) allFiles.push_back(dirs[i]->files[j]);
        std::vector<Node *> dsorted = dirs;
        std::stable_sort(dsorted.begin(), dsorted.end(), [](Node *a, Node *b) { return a->full() < b->full(); });
        allNodes = dsorted;
        for (size_t i = 0; i < allFiles.size(); i++) allNodes.push_back(allFiles[i]);
        // colisiones de hash de ruta: no soportado (el generador original usa un "collision_resolver")
        std::set<uint32_t> seen;
        for (size_t i = 0; i < allNodes.size(); i++) {
            uint32_t h = path_hash(allNodes[i]->full());
            if (seen.count(h)) { err = "colision de rutas en el PFS"; return false; }
            seen.insert(h);
        }
        // raiz: superroot (0), flat_path_table (1), uroot (2)
        inodes.clear();
        uint32_t flagsInternal = F_INTERNAL | (P.sign ? 0 : F_READONLY);
        inodes.push_back(makeInode(M_DIR | M_RX, 1, 65536, 65536, 1, 0, flagsInternal));
        inodes.push_back(makeInode(M_FILE | M_RX, 1, 0, 0, 1, 1, flagsInternal));
        Ino uroot = makeInode(M_DIR | M_RX, 1, 65536, 65536, 3, 2, P.sign ? 0 : F_READONLY);
        superDirents.clear();
        superDirents.push_back({1, 2, "flat_path_table"});
        superDirents.push_back({2, 3, "uroot"});
        root.dirents.clear();
        root.dirents.push_back({2, 4, "."});
        root.dirents.push_back({2, 5, ".."});
        // inodos de directorios (ordenados por ruta) y de ficheros (ordenados por ruta)
        inodes.push_back(uroot);  // indice 2
        root.ino = 2;
        for (size_t i = 0; i < dsorted.size(); i++) {
            Node *d = dsorted[i];
            uint32_t num = (uint32_t)inodes.size();
            inodes.push_back(makeInode(M_DIR | M_RX, 1, 65536, 0, 2, num, F_READONLY));
            d->ino = (int)num;
            d->dirents.push_back({num, 4, "."});
            d->dirents.push_back({(uint32_t)d->parent->ino, 5, ".."});
            d->parent->dirents.push_back({num, 3, d->name});
            inodes[d->parent->ino].nlink++;
        }
        std::vector<Node *> fsorted = allFiles;
        std::stable_sort(fsorted.begin(), fsorted.end(), [](Node *a, Node *b) { return a->full() < b->full(); });
        for (size_t i = 0; i < fsorted.size(); i++) {
            Node *f = fsorted[i];
            uint32_t num = (uint32_t)inodes.size();
            uint32_t fl = F_READONLY | (f->compressedFlag ? F_COMPRESSED : 0);
            Ino ino = makeInode(M_FILE | M_RX, (uint32_t)ceildiv(f->size(), bs()), f->size(), f->csize, 1, num, fl);
            if (P.sign) ino.flags &= ~(uint32_t)F_READONLY;
            f->ino = (int)num;
            f->parent->dirents.push_back({num, 2, f->name});
            inodes.push_back(ino);
        }
        // las banderas "readonly" de la raiz externa se quitan al firmar
        if (P.sign) {
            inodes[0].flags &= ~(uint32_t)F_READONLY;
            inodes[1].flags &= ~(uint32_t)F_READONLY;
            inodes[2].flags &= ~(uint32_t)F_READONLY;
            for (size_t i = 3; i < inodes.size(); i++) if (inodes[i].mode & M_DIR) { /* los directorios internos conservan readonly */ }
        }
        for (std::map<uint32_t, uint32_t>::iterator it = fpt.begin(); it != fpt.end(); ++it) {}
        fpt.clear();
        for (size_t i = 0; i < allNodes.size(); i++)
            fpt[path_hash(allNodes[i]->full())] = (uint32_t)allNodes[i]->ino | (allNodes[i]->dir ? 0x20000000u : 0u);
        allNodes.insert(allNodes.begin(), &root);
        return layout();
    }

    int64_t indirectBlocks(int64_t size) {
        int64_t spb = bs() / 36, blocks = ceildiv(size, bs()), ib = 0;
        if (blocks > 12) { blocks -= 12; ib++; }
        if (blocks > spb) { blocks -= spb; ib += 1 + ceildiv(blocks, spb); }
        return ib;
    }
    int64_t inoOffset(uint32_t number, int db = 0) { return (int64_t)bs() + SZ_S32 * number + 0x64 + 36 * db; }
    int64_t roundUp(int64_t s) { return ceildiv(s, bs()) * bs(); }
    int64_t fptSize() { return (int64_t)fpt.size() * 8; }

    // ---- disposicion de bloques (CalculateDataBlockLayout) ----
    bool layout() {
        int64_t BS = bs();
        inodeBlockSig = Ino();
        inodeBlockSig.mode = 0; inodeBlockSig.nlink = 1; inodeBlockSig.flags = F_READONLY; inodeBlockSig.size = 0x10000; inodeBlockSig.csize = 0x10000; inodeBlockSig.blocks = 1;
        if (P.sign) {
            finalSigs.push_back({0, 0x380, 0x5A0});
            hdrNdblock = 1;
            int64_t per = BS / SZ_S32;
            dinodeCount = (int64_t)inodes.size();
            dinodeBlocks = ceildiv(dinodeCount, per);
            inodeBlockSig.blocks = (uint32_t)dinodeBlocks;
            inodeBlockSig.size = dinodeBlocks * BS;
            inodeBlockSig.csize = dinodeBlocks * BS;
            inodeBlockSig.time = P.fileTime;
            inodeBlockSig.flags = 0;
            for (int i = 0; i < dinodeBlocks; i++) {
                inodeBlockSig.db[i] = 1 + i;
                finalSigs.push_back({1 + i, (int64_t)(0xB8 + 36 * i), 0x10000});
            }
            hdrNdblock += dinodeBlocks;
            inodes[superIno].db[0] = (int)(dinodeBlocks + 1);
            finalSigs.push_back({inodes[superIno].db[0], inoOffset(inodes[superIno].number), 0x10000});
            hdrNdblock += inodes[superIno].blocks;
            // flat path table
            inodes[fptIno].db[0] = inodes[superIno].db[0] + 1;
            inodes[fptIno].size = fptSize();
            inodes[fptIno].csize = fptSize();
            inodes[fptIno].blocks = (uint32_t)ceildiv(fptSize(), BS);
            finalSigs.push_back({inodes[fptIno].db[0], inoOffset(inodes[fptIno].number), 0x10000});
            for (int i = 1; i < (int)inodes[fptIno].blocks && i < 12; i++) {
                inodes[fptIno].db[i] = (int)hdrNdblock++;
                finalSigs.push_back({inodes[fptIno].db[0], inoOffset(inodes[fptIno].number, i), 0x10000});
            }
            hdrNdblock++;               // bloque vacio tras la FPT
            emptyBlock = (int)hdrNdblock;
            hdrNdblock++;
            int64_t ibStart = hdrNdblock;
            for (size_t i = 0; i < allNodes.size(); i++) hdrNdblock += indirectBlocks(allNodes[i]->size());
            int64_t spb = BS / 36;
            for (size_t k = 0; k < allNodes.size(); k++) {
                Node *n = allNodes[k];
                Ino &ino = inodes[n->ino];
                int64_t blocks = ceildiv(n->size(), BS);
                if (blocks > 12 + spb) { err = "archivo demasiado grande para el PFS"; return false; }
                ino.db[0] = (int)hdrNdblock;
                ino.blocks = (uint32_t)blocks;
                ino.size = n->dir ? roundUp(n->size()) : n->size();
                if (ino.csize == 0) ino.csize = ino.size;
                for (int i = 0; (blocks - i) > 0 && i < 12; i++) dataSigs.push_back({hdrNdblock++, inoOffset(ino.number, i), 0x10000});
                if (blocks > 12) {
                    finalSigs.push_back({ibStart, inoOffset(ino.number, 12), 0x10000});
                    int64_t po = 0;
                    for (int i = 12; (blocks - i) > 0 && i < 12 + spb; i++, po += 36) dataSigs.push_back({hdrNdblock++, ibStart * BS + po, 0x10000});
                    ibStart++;
                }
            }
        } else {
            hdrNdblock = 1;
            int64_t per = BS / SZ_D32;
            dinodeCount = (int64_t)inodes.size();
            dinodeBlocks = ceildiv(dinodeCount, per);
            inodeBlockSig.blocks = (uint32_t)dinodeBlocks;
            inodeBlockSig.size = dinodeBlocks * BS;
            inodeBlockSig.csize = dinodeBlocks * BS;
            inodeBlockSig.db[0] = (int)hdrNdblock++;
            inodeBlockSig.time = P.fileTime;
            for (int i = 1; i < dinodeBlocks; i++) { if (i < 12) inodeBlockSig.db[i] = -1; hdrNdblock++; }
            inodes[superIno].db[0] = (int)hdrNdblock;
            hdrNdblock += inodes[superIno].blocks;
            inodes[fptIno].db[0] = (int)hdrNdblock++;
            inodes[fptIno].size = fptSize();
            inodes[fptIno].csize = fptSize();
            inodes[fptIno].blocks = (uint32_t)ceildiv(fptSize(), BS);
            for (int i = 1; i < (int)inodes[fptIno].blocks && i < 12; i++) inodes[fptIno].db[i] = (int)hdrNdblock++;
            hdrNdblock++;               // bloque vacio tras la FPT (no hay collision_resolver)
            for (size_t k = 0; k < allNodes.size(); k++) {
                Node *n = allNodes[k];
                Ino &ino = inodes[n->ino];
                int64_t blocks = ceildiv(n->size(), BS);
                ino.db[0] = (int)hdrNdblock;
                ino.blocks = (uint32_t)blocks;
                ino.size = n->dir ? roundUp(n->size()) : n->size();
                if (ino.csize == 0) ino.csize = ino.size;
                for (int i = 1; i < blocks && i < 12; i++) ino.db[i] = -1;
                hdrNdblock += blocks;
            }
        }
        hdrNdblock = std::max<int64_t>(hdrNdblock, P.minBlocks);
        return true;
    }

    int64_t pfsSize() const { return hdrNdblock * P.blockSize; }

    // ---- escritura ----
    void write_ino(Bytes &img, size_t o, const Ino &d) {
        le16(img, o, d.mode); le16(img, o + 2, d.nlink); le32(img, o + 4, d.flags);
        le64(img, o + 8, (uint64_t)d.size); le64(img, o + 16, (uint64_t)d.csize);
        for (int i = 0; i < 4; i++) le64(img, o + 24 + 8 * i, (uint64_t)d.time);
        // nsec(4x4), uid, gid, unk1, unk2 = 0 (0x38..0x5F)
        le32(img, o + 0x60, d.blocks);
        if (P.sign) {
            for (int i = 0; i < 12; i++) { memcpy(&img[o + 0x64 + 36 * i], d.dbsig[i], 32); le32(img, o + 0x64 + 36 * i + 32, (uint32_t)d.db[i]); }
            for (int i = 0; i < 5; i++) { memcpy(&img[o + 0x64 + 36 * 12 + 36 * i], d.ibsig[i], 32); le32(img, o + 0x64 + 36 * 12 + 36 * i + 32, (uint32_t)d.ib[i]); }
        } else {
            for (int i = 0; i < 12; i++) le32(img, o + 0x64 + 4 * i, (uint32_t)d.db[i]);
            for (int i = 0; i < 5; i++) le32(img, o + 0x64 + 48 + 4 * i, (uint32_t)d.ib[i]);
        }
    }
    void write_dirent(Bytes &img, size_t o, const Dirent &d) {
        le32(img, o, d.ino); le32(img, o + 4, (uint32_t)d.type); le32(img, o + 8, (uint32_t)d.name.size()); le32(img, o + 12, (uint32_t)d.ent());
        memcpy(&img[o + 16], d.name.data(), d.name.size());
    }

    // devuelve la imagen final (con firmas y cifrado si procede)
    bool write(Bytes &img) {
        int64_t BS = bs();
        img.assign((size_t)pfsSize(), 0);
        // cabecera
        le64(img, 0, 1); le64(img, 8, 20130315); le64(img, 16, 0);
        img[0x18] = 0; img[0x19] = 0; img[0x1A] = 1; img[0x1B] = 0;
        uint16_t mode = (P.sign ? 1 : 0) | (P.encrypt ? 4 : 0) | 8;
        le16(img, 0x1C, mode); le16(img, 0x1E, 0);
        le32(img, 0x20, (uint32_t)BS); le32(img, 0x24, 0);
        le64(img, 0x28, 1); le64(img, 0x30, (uint64_t)dinodeCount); le64(img, 0x38, (uint64_t)hdrNdblock); le64(img, 0x40, (uint64_t)dinodeBlocks);
        le64(img, 0x48, 0);
        {   // InodeBlockSig (DinodeS64) en 0x50
            const Ino &d = inodeBlockSig;
            size_t o = 0x50;
            le16(img, o, d.mode); le16(img, o + 2, d.nlink); le32(img, o + 4, d.flags);
            le64(img, o + 8, (uint64_t)d.size); le64(img, o + 16, (uint64_t)d.csize);
            for (int i = 0; i < 4; i++) le64(img, o + 24 + 8 * i, (uint64_t)d.time);
            le32(img, o + 0x60, d.blocks);
            le32(img, o + 0x64, 0);
            for (int i = 0; i < 12; i++) { le64(img, o + 0x68 + 40 * i + 32, (uint64_t)(int64_t)d.db[i]); }
        }
        if (P.sign || P.encrypt) {
            le32(img, 0x36C, 1);
            memcpy(&img[0x370], P.seed.data(), 16);
        } else {
            le32(img, 0x368, 1);
        }
        // inodos
        size_t pos = (size_t)BS;
        for (size_t i = 0; i < inodes.size(); i++) {
            write_ino(img, pos, inodes[i]);
            pos += (size_t)inoSize();
            if ((int64_t)(pos % BS) > BS - inoSize()) pos += (size_t)(BS - pos % BS);
        }
        // dirents del superroot
        pos = (size_t)(BS * (dinodeBlocks + 1));
        for (size_t i = 0; i < superDirents.size(); i++) { write_dirent(img, pos, superDirents[i]); pos += superDirents[i].ent(); }
        // flat_path_table
        pos = (size_t)((int64_t)inodes[fptIno].db[0] * BS);
        for (std::map<uint32_t, uint32_t>::iterator it = fpt.begin(); it != fpt.end(); ++it) { le32(img, pos, it->first); le32(img, pos + 4, it->second); pos += 8; }
        // nodos
        for (size_t k = 0; k < allNodes.size(); k++) {
            Node *n = allNodes[k];
            size_t start = (size_t)((int64_t)inodes[n->ino].db[0] * BS);
            if (n->dir) {
                size_t p = start;
                int64_t startBlock = inodes[n->ino].db[0];
                for (size_t i = 0; i < n->dirents.size(); i++) {
                    write_dirent(img, p, n->dirents[i]);
                    p += n->dirents[i].ent();
                    if ((int64_t)(p % BS) > BS - 280) { p = (size_t)((++startBlock) * BS); }
                }
            } else {
                memcpy(&img[start], n->data->data(), n->data->size());
            }
        }
        if (P.sign) {
            Bytes signKey = hmac_sha256(P.ekpfs.data(), P.ekpfs.size(), genData(2), 20);
            for (size_t i = dataSigs.size(); i-- > 0;) apply_sig(img, signKey, dataSigs[i]);
            for (size_t i = finalSigs.size(); i-- > 0;) apply_sig(img, signKey, finalSigs[i]);
        }
        if (P.encrypt) {
            Bytes enc = hmac_sha256(P.ekpfs.data(), P.ekpfs.size(), genData(1), 20);
            XtsEnc x(&enc[16], &enc[0]);
            int64_t total = (pfsSize() + 0xFFF) / 0x1000;
            int64_t s = 16;
            while (s < total) {
                if (s / 0x10 == emptyBlock) s += 16;
                if (s >= total) break;
                x.encryptSector(&img[(size_t)s * 0x1000], 0x1000, (uint64_t)s);
                s++;
            }
        }
        return true;
    }
    uint8_t gd[20];
    const uint8_t *genData(uint32_t index) {
        le32b(gd, index);
        memcpy(gd + 4, P.seed.data(), 16);
        return gd;
    }
    static void le32b(uint8_t *d, uint32_t v) { for (int i = 0; i < 4; i++) d[i] = (uint8_t)(v >> (8 * i)); }
    void apply_sig(Bytes &img, const Bytes &key, const Sig &s) {
        Bytes h = hmac_sha256(key.data(), key.size(), &img[(size_t)(s.block * bs())], (size_t)s.size);
        memcpy(&img[(size_t)s.off], h.data(), 32);
        le32(img, (size_t)s.off + 32, (uint32_t)s.block);
    }
};

// Imagen interna (sin firmar ni cifrar).
static inline bool build_inner(const std::vector<FileIn> &files, int64_t fileTime, Bytes &out, std::string &err) {
    Builder b;
    b.P.blockSize = 0x10000;
    b.P.fileTime = fileTime;
    if (!b.setup(files)) { err = b.err; return false; }
    if (!b.write(out)) { err = b.err; return false; }
    return true;
}

// Imagen externa: un solo archivo "pfs_image.dat" = cabecera PFSC + imagen interna.
static inline bool build_outer(const Bytes &inner, const Bytes &ekpfs, int64_t fileTime, Bytes &out, std::string &err) {
    const int64_t BSZ = 0x10000;
    int64_t numBlocks = ceildiv((int64_t)inner.size(), BSZ);
    int64_t ptSize = 8 + numBlocks * 8;
    int64_t addl = ((ptSize - 0xFC00) + 0xFFFF) / 0x10000;
    int64_t hdrSize = 0x10000 + (addl > 0 ? BSZ * addl : 0);
    Bytes file((size_t)hdrSize + inner.size(), 0);
    file[0] = 'P'; file[1] = 'F'; file[2] = 'S'; file[3] = 'C';
    le32(file, 8, 6); le32(file, 12, 0x10000); le64(file, 0x10, 0x10000); le64(file, 0x18, 0x400);
    le64(file, 0x20, (uint64_t)hdrSize); le64(file, 0x28, (uint64_t)(numBlocks * BSZ));
    for (int64_t i = 0; i <= numBlocks; i++) le64(file, (size_t)(0x400 + i * 8), (uint64_t)(hdrSize + i * BSZ));
    memcpy(&file[(size_t)hdrSize], inner.data(), inner.size());
    std::vector<FileIn> fi;
    fi.push_back({"pfs_image.dat", &file, true, (int64_t)inner.size()});
    Builder b;
    b.P.blockSize = 0x10000;
    b.P.encrypt = true;
    b.P.sign = true;
    b.P.ekpfs = ekpfs;
    b.P.seed = Bytes(16, 0);
    b.P.fileTime = fileTime;
    if (!b.setup(fi)) { err = b.err; return false; }
    if (!b.write(out)) { err = b.err; return false; }
    return true;
}

}  // namespace pfs
