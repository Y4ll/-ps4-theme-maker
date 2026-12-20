// Constructor de .pkg de tema para PS4 (fpkg, passcode de 32 ceros) dentro de la propia consola.
// Port a C++ de OpenOrbis/LibOrbisPkg (PKG/PkgBuilder.cs, Pkg.cs, Entry.cs, PkgWriter.cs, Rif/LicenseDat.cs, SFO/ParamSfo.cs).
// Solo soporta el tipo "pkg_ps4_theme" (CATEGORY=ac, IRO_TAG=2) con la cabecera tal como la deja el workflow parchado
// (iro_tag = 2 en la cabecera, offset 0x98).
#pragma once
#include "pfsbuild.h"
#include "pkgkeys.h"

namespace pkgb {

using pfs::le32;
using pfs::le64;

static inline void be16(Bytes &b, size_t o, uint16_t v) { b[o] = (uint8_t)(v >> 8); b[o + 1] = (uint8_t)v; }
static inline void be32(Bytes &b, size_t o, uint32_t v) { for (int i = 0; i < 4; i++) b[o + i] = (uint8_t)(v >> (24 - 8 * i)); }
static inline void be64(Bytes &b, size_t o, uint64_t v) { for (int i = 0; i < 8; i++) b[o + i] = (uint8_t)(v >> (56 - 8 * i)); }
static inline uint32_t rbe32(const Bytes &b, size_t o) { return (uint32_t)b[o] << 24 | (uint32_t)b[o + 1] << 16 | (uint32_t)b[o + 2] << 8 | b[o + 3]; }

// ---------------- param.sfo ----------------
struct SfoVal { std::string name; uint16_t type; Bytes data; int maxlen; };
struct Sfo {
    std::vector<SfoVal> v;
    int find(const std::string &n) const { for (size_t i = 0; i < v.size(); i++) if (v[i].name == n) return (int)i; return -1; }
    void set_str(const std::string &n, const std::string &s, int maxlen) {
        SfoVal x; x.name = n; x.type = 0x204; x.maxlen = maxlen; x.data.assign(s.begin(), s.end()); x.data.push_back(0);
        int i = find(n); if (i >= 0) v[i] = x; else v.push_back(x);
    }
    void set_int(const std::string &n, int32_t val) {
        SfoVal x; x.name = n; x.type = 0x404; x.maxlen = 4; x.data.resize(4);
        for (int k = 0; k < 4; k++) x.data[k] = (uint8_t)((uint32_t)val >> (8 * k));
        int i = find(n); if (i >= 0) v[i] = x; else v.push_back(x);
    }
    std::string to_string(const std::string &n) const {  // como Value.ToString() de LibOrbisPkg
        int i = find(n);
        if (i < 0) return "";
        const SfoVal &x = v[i];
        if (x.type == 0x404) { uint32_t u = (uint32_t)x.data[0] | (uint32_t)x.data[1] << 8 | (uint32_t)x.data[2] << 16 | (uint32_t)x.data[3] << 24; char b[16]; snprintf(b, sizeof(b), "0x%08x", u); return b; }
        std::string s((const char *)x.data.data(), x.data.size());
        if (x.type == 0x204 && !s.empty() && s[s.size() - 1] == 0) s.resize(s.size() - 1);
        return s;
    }
    Bytes serialize() {
        std::sort(v.begin(), v.end(), [](const SfoVal &a, const SfoVal &b) { return a.name < b.name; });
        int keyOff = 0x14 + (int)v.size() * 0x10, keySize = 0, dataSize = 0;
        for (size_t i = 0; i < v.size(); i++) { keySize += (int)v[i].name.size() + 1; dataSize += v[i].maxlen; }
        int dataOff = keyOff + keySize;
        if (dataOff % 4) dataOff += 4 - dataOff % 4;
        Bytes o((size_t)(dataOff + dataSize), 0);
        be32(o, 0, 0x00505346);
        le32(o, 4, 0x101); le32(o, 8, (uint32_t)keyOff); le32(o, 12, (uint32_t)dataOff); le32(o, 16, (uint32_t)v.size());
        int ko = 0, dof = 0;
        for (size_t i = 0; i < v.size(); i++) {
            size_t p = 0x14 + 0x10 * i;
            pfs::le16(o, p, (uint16_t)ko); pfs::le16(o, p + 2, v[i].type);
            le32(o, p + 4, (uint32_t)v[i].data.size()); le32(o, p + 8, (uint32_t)v[i].maxlen); le32(o, p + 12, (uint32_t)dof);
            memcpy(&o[(size_t)(keyOff + ko)], v[i].name.data(), v[i].name.size());
            memcpy(&o[(size_t)(dataOff + dof)], v[i].data.data(), v[i].data.size());
            ko += (int)v[i].name.size() + 1;
            dof += v[i].maxlen;
        }
        return o;
    }
    bool parse(const Bytes &b) {
        if (b.size() < 0x14 || rbe32(b, 0) != 0x00505346) return false;
        auto L = [&](size_t o) { return (uint32_t)b[o] | (uint32_t)b[o + 1] << 8 | (uint32_t)b[o + 2] << 16 | (uint32_t)b[o + 3] << 24; };
        uint32_t ks = L(8), ds = L(12), n = L(16);
        v.clear();
        for (uint32_t i = 0; i < n; i++) {
            size_t p = 0x14 + 0x10 * i;
            if (p + 16 > b.size()) return false;
            uint16_t ko = (uint16_t)(b[p] | b[p + 1] << 8), ty = (uint16_t)(b[p + 2] | b[p + 3] << 8);
            uint32_t len = L(p + 4), mx = L(p + 8), dof = L(p + 12);
            SfoVal x;
            x.name = (const char *)&b[ks + ko]; x.type = ty; x.maxlen = (int)mx;
            if (ds + dof + len > b.size()) return false;
            x.data.assign(b.begin() + ds + dof, b.begin() + ds + dof + len);
            v.push_back(x);
        }
        return true;
    }
};

// ---------------- identificadores de entradas ----------------
enum {
    E_DIGESTS = 0x1, E_ENTRY_KEYS = 0x10, E_IMAGE_KEY = 0x20, E_GENERAL_DIGESTS = 0x80, E_METAS = 0x100, E_ENTRY_NAMES = 0x200,
    E_LICENSE_DAT = 0x400, E_LICENSE_INFO = 0x401, E_PSRESERVED = 0x409, E_PARAM_SFO = 0x1000,
};

// Nombre de archivo de sce_sys -> id de entrada del PKG (0 = no es una entrada: va dentro del PFS)
static inline uint32_t entry_id_for(const std::string &n) {
    struct M { const char *name; uint32_t id; };
    static const M tab[] = {
        {"param.sfo", 0x1000}, {"pic1.png", 0x1006}, {"pubtoolinfo.dat", 0x1007}, {"shareparam.json", 0x100B}, {"shareoverlayimage.png", 0x100C},
        {"save_data.png", 0x100D}, {"shareprivacyguardimage.png", 0x100E}, {"icon0.png", 0x1200}, {"pic0.png", 0x1220}, {"snd0.at9", 0x1240},
        {"changeinfo/changeinfo.xml", 0x1260}, {"icon0.dds", 0x1280}, {"pic0.dds", 0x12A0}, {"pic1.dds", 0x12C0},
        {"pronunciation.xml", 0x1004}, {"pronunciation.sig", 0x1005},
    };
    for (size_t i = 0; i < sizeof(tab) / sizeof(tab[0]); i++) if (n == tab[i].name) return tab[i].id;
    int k = -1;
    if (sscanf(n.c_str(), "icon0_%d.png", &k) == 1 && k >= 0 && k < 31) return 0x1201 + (uint32_t)k;
    if (sscanf(n.c_str(), "pic1_%d.png", &k) == 1 && k >= 0 && k < 31) return 0x1241 + 0 + (uint32_t)k;
    return 0;
}

struct Entry {
    uint32_t id;
    std::string name;  // "" = sin nombre
    Bytes data;
    uint32_t flags1 = 0, flags2 = 0, nameOff = 0, dataOff = 0, dataSize = 0;
};

static inline Bytes compute_keys(const std::string &cid, const std::string &pass, uint32_t index) {
    uint8_t ib[4];
    for (int i = 0; i < 4; i++) ib[i] = (uint8_t)(index >> (24 - 8 * i));
    uint8_t cid48[48] = {0};
    memcpy(cid48, cid.data(), cid.size());
    Bytes a = sha256(ib, 4), b = sha256(cid48, 48);
    Bytes d(96);
    memcpy(&d[0], a.data(), 32); memcpy(&d[32], b.data(), 32); memcpy(&d[64], pass.data(), 32);
    return sha256(d);
}

static inline Bytes entry_meta_bytes(const Entry &e) {
    Bytes m(32, 0);
    be32(m, 0, e.id); be32(m, 4, e.nameOff); be32(m, 8, e.flags1); be32(m, 12, e.flags2); be32(m, 16, e.dataOff); be32(m, 20, e.dataSize);
    return m;
}

static inline uint64_t align_up(uint64_t v, uint64_t a) { return v % a ? v + a - v % a : v; }

struct PkgIn {
    std::string contentId;      // 36 caracteres
    std::string passcode;       // 32 caracteres ("000...")
    int64_t timestamp = 0;      // segundos Unix para los inodos del PFS
    std::string cdate;          // YYYYMMDD (c_date de PUBTOOLINFO)
    std::vector<pfs::FileIn> files;  // rutas relativas a la raiz del proyecto (incluye sce_sys/param.sfo)
};

// Construye el .pkg completo en memoria.
static inline bool build_theme_pkg(const PkgIn &in0, Bytes &out, std::string &err) {
    PkgIn in = in0;
    std::sort(in.files.begin(), in.files.end(), [](const pfs::FileIn &a, const pfs::FileIn &b) { return a.path < b.path; });
    if (in.contentId.size() != 36 || in.passcode.size() != 32) { err = "content_id o passcode con largo incorrecto"; return false; }
    // 1) param.sfo
    const Bytes *sfoRaw = NULL;
    for (size_t i = 0; i < in.files.size(); i++) if (in.files[i].path == "sce_sys/param.sfo") sfoRaw = in.files[i].data;
    if (!sfoRaw) { err = "falta sce_sys/param.sfo"; return false; }
    Sfo sfo;
    if (!sfo.parse(*sfoRaw)) { err = "param.sfo no valido"; return false; }
    // 2) PFS: archivos que NO son entradas del PKG
    std::vector<pfs::FileIn> pfsFiles;
    std::vector<std::pair<uint32_t, const pfs::FileIn *> > sceEntries;
    for (size_t i = 0; i < in.files.size(); i++) {
        const std::string &p = in.files[i].path;
        if (p.compare(0, 8, "sce_sys/") == 0) {
            std::string rel = p.substr(8);
            uint32_t id = entry_id_for(rel);
            if (id) { if (rel != "param.sfo") sceEntries.push_back(std::make_pair(id, &in.files[i])); continue; }
        }
        pfsFiles.push_back(in.files[i]);
    }
    // dirs del PFS: se derivan de TODAS las rutas (como el gp4), asi que sce_sys aparece aunque quede vacio
    std::set<std::string> extraDirs;
    Bytes inner, outer;
    {
        std::vector<pfs::FileIn> forTree = pfsFiles;
        // un directorio sin archivos propios se representa con un archivo marcador que se elimina despues: se maneja en build_inner con dirs extra
        (void)forTree;
    }
    std::vector<pfs::FileIn> innerIn = pfsFiles;
    // marcador de directorios vacios: archivos con nombre especial "\x01dir" que build_tree convierte en dir sin archivo
    for (size_t i = 0; i < in.files.size(); i++) {
        const std::string &p = in.files[i].path;
        size_t sl = p.find('/');
        while (sl != std::string::npos) { extraDirs.insert(p.substr(0, sl)); sl = p.find('/', sl + 1); }
    }
    static const Bytes kEmpty;
    for (std::set<std::string>::iterator it = extraDirs.begin(); it != extraDirs.end(); ++it) {
        bool has = false;
        for (size_t i = 0; i < pfsFiles.size(); i++) if (pfsFiles[i].path.compare(0, it->size() + 1, *it + "/") == 0) { has = true; break; }
        if (!has) innerIn.push_back({*it + "/\x01", &kEmpty, false, 0});
    }
    if (!pfs::build_inner(innerIn, in.timestamp, inner, err)) return false;
    Bytes ekpfs = compute_keys(in.contentId, in.passcode, 1);
    if (!pfs::build_outer(inner, ekpfs, in.timestamp, outer, err)) return false;
    uint64_t pfsSize = outer.size();

    // 3) param.sfo final (PUBTOOLINFO / PUBTOOLVER) con el tamano del paquete conocido
    uint64_t pkgSizeEst = 0x80000 + pfsSize;
    {
        char b[200];
        snprintf(b, sizeof(b), "c_date=%s,img0_l0_size=%llu,img0_l1_size=0,img0_sc_ksize=512,img0_pc_ksize=832", in.cdate.c_str(), (unsigned long long)((pkgSizeEst + 0xFFFFF) / (1024 * 1024)));
        sfo.set_str("PUBTOOLINFO", b, 0x200);
        sfo.set_int("PUBTOOLVER", 0x02890000);
    }
    Bytes sfoBytes = sfo.serialize();

    // 4) entradas
    std::vector<Entry> ents;
    auto add = [&](uint32_t id, const std::string &name, const Bytes &data) { Entry e; e.id = id; e.name = name; e.data = data; ents.push_back(e); return (int)ents.size() - 1; };
    // ENTRY_KEYS
    Bytes keys(2048, 0);
    {
        uint8_t cid48[48] = {0};
        memcpy(cid48, in.contentId.data(), 36);
        Bytes seedDigest = sha256(cid48, 48);
        memcpy(&keys[0], seedDigest.data(), 32);
        for (uint32_t i = 0; i < 7; i++) {
            Bytes pk = compute_keys(in.contentId, in.passcode, i);
            Bytes d = sha256(pk);
            for (int k = 0; k < 32; k++) d[k] ^= pk[k];
            memcpy(&keys[32 + 32 * i], d.data(), 32);
            Bytes enc = rsa2048_encrypt_key(K_PKG_PUB[i], i == 0 ? (const uint8_t *)in.passcode.data() : pk.data());
            memcpy(&keys[32 + 224 + 256 * i], enc.data(), 256);
        }
    }
    int iKeys = add(E_ENTRY_KEYS, "", keys);
    Bytes imgKey = rsa2048_encrypt_key(K_FAKE_N, ekpfs.data());
    int iImage = add(E_IMAGE_KEY, "", imgKey);
    int iGen = add(E_GENERAL_DIGESTS, "", Bytes(0x180, 0));
    int iMetas = add(E_METAS, "", Bytes());
    int iDigests = add(E_DIGESTS, "", Bytes());
    int iNames = add(E_ENTRY_NAMES, "", Bytes());
    // license.dat / license.info
    Bytes lic(0x400, 0);
    {
        be32(lic, 0, 0x52494600); be16(lic, 4, 1); be16(lic, 6, 0xFFFF);
        be64(lic, 16, 1364222275ULL); be64(lic, 24, 0x7FFFFFFFFFFFFFFFULL);
        memcpy(&lic[32], in.contentId.data(), 36);
        be16(lic, 80, 0x200); be16(lic, 82, 0xF); be16(lic, 84, 0x1B); be16(lic, 86, 0);
        be32(lic, 88, 0); be32(lic, 92, 0); be32(lic, 96, 0); be32(lic, 100, 1); be32(lic, 104, 0);
        uint8_t cid48[48] = {0};
        memcpy(cid48, in.contentId.data(), 36);
        Bytes t = sha256(cid48, 48);
        uint8_t iv[16];
        memcpy(iv, t.data(), 16);
        uint8_t secret[144] = {0};
        memcpy(secret, t.data() + 16, 16);
        aes_cbc_encrypt(secret, 144, K_RIF_AES, iv);
        memcpy(&lic[0x260], iv, 16);
        memcpy(&lic[0x270], secret, 144);
        Bytes h = sha256(lic.data(), 0x300);
        Bytes sig = rsa2048_sign_sha256(h.data(), K_RIF_N, K_RIF_D);
        memcpy(&lic[0x300], sig.data(), 256);
    }
    int iLic = add(E_LICENSE_DAT, "", lic);
    Bytes linfo(0x200, 0);
    memcpy(&linfo[0], in.contentId.data(), 36);
    be32(linfo, 64 + 0, 0); be32(linfo, 68, 0x1B); be32(linfo, 72, 0); be32(linfo, 76, 1);
    int iLinfo = add(E_LICENSE_INFO, "", linfo);
    int iSfo = add(E_PARAM_SFO, "param.sfo", sfoBytes);
    int iPsr = add(E_PSRESERVED, "", Bytes(0x2000, 0));
    for (size_t i = 0; i < sceEntries.size(); i++) {
        std::string nm = sceEntries[i].second->path.substr(8);
        add(sceEntries[i].first, nm, *sceEntries[i].second->data);
    }
    (void)iImage; (void)iGen; (void)iPsr;
    size_t N = ents.size();

    // nombres: primera pasada en orden de nombre (las entradas sin nombre dan offset 0)
    Bytes nameTab(1, 0);
    {
        std::vector<size_t> idx;
        for (size_t i = 0; i < N; i++) if (!ents[i].name.empty()) idx.push_back(i);
        std::stable_sort(idx.begin(), idx.end(), [&](size_t a, size_t b) { return ents[a].name < ents[b].name; });
        for (size_t k = 0; k < idx.size(); k++) {
            Entry &e = ents[idx[k]];
            e.nameOff = (uint32_t)nameTab.size();
            nameTab.insert(nameTab.end(), e.name.begin(), e.name.end());
            nameTab.push_back(0);
        }
    }
    ents[iNames].data = nameTab;
    ents[iDigests].data = Bytes(N * 32, 0);
    ents[iMetas].data = Bytes(N * 32, 0);

    // flags / claves (flagMap / keyMap de PkgBuilder)
    for (size_t i = 0; i < N; i++) {
        Entry &e = ents[i];
        switch (e.id) {
            case E_DIGESTS: e.flags1 = 0x40000000; break;
            case E_ENTRY_KEYS: e.flags1 = 0x60000000; break;
            case E_IMAGE_KEY: e.flags1 = 0xE0000000; e.flags2 = 3u << 12; break;
            case E_GENERAL_DIGESTS: e.flags1 = 0x60000000; break;
            case E_METAS: e.flags1 = 0x60000000; break;
            case E_ENTRY_NAMES: e.flags1 = 0x40000000; break;
            case E_LICENSE_DAT: e.flags1 = 0x80000000; e.flags2 = 3u << 12; break;
            case E_LICENSE_INFO: e.flags1 = 0x80000000; e.flags2 = 2u << 12; break;
        }
    }
    // offsets
    uint64_t bodyOffset = 0x2000, dataOffset = bodyOffset;
    for (size_t i = 0; i < N; i++) {
        ents[i].dataOff = (uint32_t)dataOffset;
        ents[i].dataSize = (uint32_t)ents[i].data.size();
        dataOffset = align_up(dataOffset + ents[i].dataSize, 16);
    }
    uint64_t bodySize = dataOffset - bodyOffset;
    uint64_t bodySizeAligned = align_up(bodyOffset + bodySize, 0x80000) - bodyOffset;
    uint64_t pfsOffset = bodyOffset + bodySizeAligned;
    uint64_t packageSize = bodyOffset + bodySizeAligned + pfsSize;
    uint32_t mainEnt = (uint32_t)(ents[iKeys].dataSize + ents[iImage].dataSize + ents[iGen].dataSize + ents[iMetas].dataSize + ents[iDigests].dataSize);

    out.assign((size_t)packageSize, 0);
    memcpy(&out[(size_t)pfsOffset], outer.data(), outer.size());

    // cabecera (se escribe varias veces: se rellena en un buffer)
    Bytes hb(0x1000, 0);
    uint8_t sc1[32] = {0}, sc2[32] = {0}, dth[32] = {0}, bdg[32] = {0}, pfsImg[32], pfsSigned[32];
    auto write_header = [&]() {
        hb[0] = 0x7f; hb[1] = 'C'; hb[2] = 'N'; hb[3] = 'T';
        be32(hb, 4, 1); be32(hb, 8, 0); be32(hb, 0xC, 0xF);
        be32(hb, 0x10, (uint32_t)N); be16(hb, 0x14, 6); be16(hb, 0x16, (uint16_t)N);
        be32(hb, 0x18, 0x2A80); be32(hb, 0x1C, mainEnt);
        be64(hb, 0x20, bodyOffset); be64(hb, 0x28, bodySizeAligned);
        memset(&hb[0x40], 0, 0x30);
        memcpy(&hb[0x40], in.contentId.data(), 36);
        be32(hb, 0x70, 0xF); be32(hb, 0x74, 0x1B); be32(hb, 0x78, 0x08000000u | 0x02000000u);
        be32(hb, 0x7C, 0); be32(hb, 0x80, 0x20161020); be32(hb, 0x84, 0x1738551);
        be32(hb, 0x98, 2);   // iro_tag = SS_THEME (como el workflow parchado)
        be32(hb, 0x9C, 1);
        memcpy(&hb[0x100], sc1, 32); memcpy(&hb[0x120], sc2, 32); memcpy(&hb[0x140], dth, 32); memcpy(&hb[0x160], bdg, 32);
        be32(hb, 0x400, 1); be32(hb, 0x404, 1);
        be64(hb, 0x408, 0x80000000000003CCULL);
        be64(hb, 0x410, pfsOffset); be64(hb, 0x418, pfsSize);
        be64(hb, 0x420, 0); be64(hb, 0x428, packageSize);   // mount_image_offset = 0; mount_image_size = package_size
        be64(hb, 0x430, packageSize);
        be32(hb, 0x438, 0x10000); be32(hb, 0x43C, 0xD0000);
        memcpy(&hb[0x440], pfsImg, 32); memcpy(&hb[0x460], pfsSigned, 32);
        be64(hb, 0x480, 0); be64(hb, 0x488, 0);
    };
    // FinishPkg: digests del PFS
    {
        Bytes a = sha256(&out[(size_t)pfsOffset], 0x10000), b = sha256(&out[(size_t)pfsOffset], (size_t)pfsSize);
        memcpy(pfsSigned, a.data(), 32); memcpy(pfsImg, b.data(), 32);
    }
    // general digests
    Bytes gd(0x180, 0);
    {
        write_header();
        Sha256 hs;
        hs.update(hb.data(), 64);
        hs.update(&hb[0x400], 128);
        uint8_t headerDigest[32];
        hs.final(headerDigest);
        std::string major = "ATTRIBUTE" + sfo.to_string("ATTRIBUTE");
        if (sfo.find("ATTRIBUTE2") >= 0) major += "ATTRIBUTE2" + sfo.to_string("ATTRIBUTE2");
        major += "CATEGORY" + sfo.to_string("CATEGORY") + "FORMAT" + sfo.to_string("FORMAT") + "PUBTOOLVER" + sfo.to_string("PUBTOOLVER");
        Bytes majorDigest = sha256(major.data(), major.size());
        Bytes cd;
        {
            Bytes m(36 + 12 + 4 + 4 + 32 + 32, 0);
            memcpy(&m[0], in.contentId.data(), 36);
            be32(m, 48, 0xF); be32(m, 52, 0x1B);
            memcpy(&m[56], pfsImg, 32); memcpy(&m[88], majorDigest.data(), 32);
            cd = sha256(m);
        }
        Bytes paramDigest = sha256(sfoBytes);
        be16(gd, 0, 0xD256); be16(gd, 2, 0x100);
        be32(gd, 28, 0x08 | 0x04 | 0x02 | 0x20 | 0x40);
        memcpy(&gd[32], cd.data(), 32);          // ContentDigest
        memcpy(&gd[64], pfsImg, 32);             // GameDigest
        memcpy(&gd[96], headerDigest, 32);       // HeaderDigest
        // SystemDigest (128) = 0
        memcpy(&gd[160], majorDigest.data(), 32);
        memcpy(&gd[192], paramDigest.data(), 32);
    }
    ents[iGen].data = gd;

    // metas ordenadas por id
    std::vector<size_t> order(N);
    for (size_t i = 0; i < N; i++) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return ents[a].id < ents[b].id; });
    Bytes metas(N * 32, 0);
    for (size_t k = 0; k < N; k++) { Bytes m = entry_meta_bytes(ents[order[k]]); memcpy(&metas[k * 32], m.data(), 32); }
    ents[iMetas].data = metas;

    // cuerpo (con cifrado de las entradas marcadas)
    for (size_t i = 0; i < N; i++) {
        Entry &e = ents[i];
        Bytes d = e.data;
        if (e.flags1 & 0x80000000u) {
            uint32_t keyIdx = (e.flags2 & 0xF000) >> 12;
            Bytes mb = entry_meta_bytes(e), ck = compute_keys(in.contentId, in.passcode, keyIdx);
            Bytes cat = mb;
            cat.insert(cat.end(), ck.begin(), ck.end());
            Bytes ivk = sha256(cat);
            aes_cbc_encrypt(d.data(), d.size(), &ivk[16], &ivk[0]);
        }
        memcpy(&out[e.dataOff], d.data(), d.size());
    }
    // digests por entrada (indices >= 1 de la tabla ordenada por id)
    {
        uint32_t digestsOff = ents[iDigests].dataOff;
        Bytes table(N * 32, 0);
        for (size_t k = 1; k < N; k++) {
            const Entry &e = ents[order[k]];
            Bytes h = sha256(&out[e.dataOff], e.dataSize);
            memcpy(&table[32 * k], h.data(), 32);
            memcpy(&out[digestsOff + 32 * k], h.data(), 32);
        }
        Bytes bd = sha256(&out[(size_t)bodyOffset], (size_t)bodySizeAligned);
        memcpy(bdg, bd.data(), 32);
        Bytes th = sha256(table);
        memcpy(dth, th.data(), 32);
        Bytes cat;
        int five[5] = {iKeys, iImage, iGen, iMetas, iDigests};
        for (int k = 0; k < 5; k++) { const Entry &e = ents[five[k]]; cat.insert(cat.end(), out.begin() + e.dataOff, out.begin() + e.dataOff + e.dataSize); }
        if (cat.size() != mainEnt) { err = "main_ent_data_size no coincide"; return false; }
        Bytes h1 = sha256(cat);
        memcpy(sc1, h1.data(), 32);
        Bytes cat2;
        int four[4] = {iKeys, iImage, iGen, iMetas};
        for (int k = 0; k < 4; k++) {
            const Entry &e = ents[four[k]];
            size_t sz = e.dataSize;
            if (four[k] == iMetas) sz = 6 * 0x20;
            cat2.insert(cat2.end(), out.begin() + e.dataOff, out.begin() + e.dataOff + sz);
        }
        Bytes h2 = sha256(cat2);
        memcpy(sc2, h2.data(), 32);
    }
    write_header();
    memcpy(&out[0], hb.data(), 0x5A0);
    {
        Bytes hd = sha256(&out[0], 0xFE0);
        memcpy(&out[0xFE0], hd.data(), 32);
        Bytes h = sha256(&out[0], 0x1000);
        Bytes sig = rsa2048_encrypt_key(K_PKG_PUB[3], h.data());
        memcpy(&out[0x1000], sig.data(), 256);
    }
    (void)iLic; (void)iLinfo; (void)iSfo;
    return true;
}

}  // namespace pkgb
