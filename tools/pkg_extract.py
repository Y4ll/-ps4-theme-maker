#!/usr/bin/env python3
"""Extrae un .pkg de tema (hecho por LibOrbisPkg, passcode 32 ceros) a una carpeta Image0 + params.json.
Sirve para comparar byte a byte el constructor C++ (app/src/pkgbuild.h) contra el original."""
import sys, os, json, struct, hmac, hashlib
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

def u32be(b, o): return struct.unpack_from('>I', b, o)[0]

def compute_keys(cid, passcode, idx):
    d = hashlib.sha256(struct.pack('>I', idx)).digest() + hashlib.sha256(cid.encode().ljust(48, b'\0') if isinstance(cid, str) else cid).digest() + passcode.encode()
    return hashlib.sha256(d).digest()

def main(pkg_path, out):
    d = open(pkg_path, 'rb').read()
    assert d[:4] == b'\x7fCNT'
    cid = d[0x40:0x40 + 36].decode()
    ent_cnt = struct.unpack_from('>I', d, 0x10)[0]
    meta_off = struct.unpack_from('>I', d, 0x18)[0]
    pfs_off, pfs_size = struct.unpack_from('>QQ', d, 0x410)[0], struct.unpack_from('>Q', d, 0x418)[0]
    metas = []
    for i in range(ent_cnt):
        id_, no, f1, f2, doff, dsz = struct.unpack_from('>6I', d, meta_off + i * 32)
        metas.append((id_, no, f1, f2, doff, dsz))
    ents = {m[0]: d[m[4]:m[4] + m[5]] for m in metas}
    os.makedirs(out, exist_ok=True)
    # nombres de entradas
    names_tab = ents[0x200]
    def name_at(o): return names_tab[o:names_tab.index(b'\0', o)].decode()
    sce = {}
    for m in metas:
        if m[1]:
            sce[name_at(m[1])] = ents[m[0]]
    # PFS exterior
    pfs = bytearray(d[pfs_off:pfs_off + pfs_size])
    seed = bytes(pfs[0x370:0x380])
    ekpfs = compute_keys(cid, '0' * 32, 1)
    enc = hmac.new(ekpfs, struct.pack('<I', 1) + seed, hashlib.sha256).digest()
    tweak, dkey = enc[:16], enc[16:32]
    bs = struct.unpack_from('<I', pfs, 0x20)[0]
    ndblock = struct.unpack_from('<q', pfs, 0x38)[0]
    dcount = struct.unpack_from('<q', pfs, 0x30)[0]
    dib = struct.unpack_from('<q', pfs, 0x40)[0]
    # bloque vacio sin cifrar = 2 bloques despues de la tabla de rutas: se detecta probando
    total_sectors = (len(pfs) + 0xFFF) // 0x1000
    def dec_sector(n):
        c = Cipher(algorithms.AES(dkey + tweak), modes.XTS(n.to_bytes(16, 'little'))).decryptor()
        return c.update(bytes(pfs[n * 0x1000:(n + 1) * 0x1000])) + c.finalize()
    # inodos S32 (0x2C8): estan en los bloques 1..dib
    plain = bytearray(pfs)
    for n in range(16, total_sectors):
        plain[n * 0x1000:(n + 1) * 0x1000] = dec_sector(n)
    def ino_s32(i):
        per = bs // 0x2C8
        blk = 1 + i // per
        o = blk * bs + (i % per) * 0x2C8
        mode, nl, fl, size, csize = struct.unpack_from('<HHIqq', plain, o)
        t = struct.unpack_from('<4q', plain, o + 24)
        db0 = struct.unpack_from('<i', plain, o + 0x64 + 32)[0]
        blocks = struct.unpack_from('<I', plain, o + 0x60)[0]
        return dict(mode=mode, flags=fl, size=size, t=t, db0=db0, blocks=blocks)
    # el archivo pfs_image.dat: primer inodo que sea fichero no interno
    img = None
    for i in range(dcount):
        ino = ino_s32(i)
        if (ino['mode'] & 0x8000) and not (ino['flags'] & 0x20000) and i > 1:
            img = ino; break
    assert img, 'no se encontro pfs_image.dat'
    # si cayo en el collision_resolver (interno), ya filtrado; el empty block no cifrado puede corromper: reintentar leyendo del original en ese bloque
    start = img['db0'] * bs
    pfsc = bytes(plain[start:start + img['size']])
    assert pfsc[:4] == b'PFSC'
    hdr_size = struct.unpack_from('<q', pfsc, 0x20)[0]
    inner = pfsc[hdr_size:]
    # PFS interior (sin cifrar, D32)
    ibs = struct.unpack_from('<I', inner, 0x20)[0]
    idc = struct.unpack_from('<q', inner, 0x30)[0]
    def ino_d32(i):
        per = ibs // 0xA8
        o = ibs + (i // per) * ibs + (i % per) * 0xA8
        mode, nl, fl, size, csize = struct.unpack_from('<HHIqq', inner, o)
        t = struct.unpack_from('<4q', inner, o + 24)
        blocks = struct.unpack_from('<I', inner, o + 0x60)[0]
        db0 = struct.unpack_from('<i', inner, o + 0x64)[0]
        return dict(mode=mode, flags=fl, size=size, t=t, db0=db0, blocks=blocks)
    def dirents(ino):
        out = []
        o = ino['db0'] * ibs
        end = o + ino['size']
        pos = o
        while pos < o + ino['blocks'] * ibs:
            if (pos % ibs) > ibs - 280:
                pos = (pos // ibs + 1) * ibs
            if pos >= o + ino['blocks'] * ibs: break
            i, typ, nlen, esz = struct.unpack_from('<IiII', inner, pos)
            if esz == 0: break
            out.append((i, typ, inner[pos + 16:pos + 16 + nlen].decode()))
            pos += esz
        return out
    # raiz uroot = ultimo inodo de tipo dir con flags sin 'internal' y nlink>=3
    # (Los inodos: 0 superroot, 1 fpt, [2 collision], uroot)
    root_i = 2
    if ino_d32(2)['flags'] & 0x20000: root_i = 3
    root = ino_d32(root_i)
    times = root['t'][0]
    files = {}
    def walk(i, path):
        for (ci, typ, name) in dirents(ino_d32(i)):
            if typ in (4, 5): continue
            if typ == 3: walk(ci, path + name + '/')
            else:
                ino = ino_d32(ci)
                files[path + name] = inner[ino['db0'] * ibs: ino['db0'] * ibs + ino['size']]
    walk(root_i, '')
    for k, v in files.items():
        p = os.path.join(out, 'Image0', k); os.makedirs(os.path.dirname(p), exist_ok=True); open(p, 'wb').write(v)
    for k, v in sce.items():
        if k == 'param.sfo': continue
        p = os.path.join(out, 'Image0', 'sce_sys', k); os.makedirs(os.path.dirname(p), exist_ok=True); open(p, 'wb').write(v)
    sfo = sce.get('param.sfo') or ents[0x1000]
    os.makedirs(os.path.join(out, 'Image0', 'sce_sys'), exist_ok=True)
    open(os.path.join(out, 'sfo_final.bin'), 'wb').write(sfo)
    params = dict(content_id=cid, timestamp=times, pfs_size=pfs_size, pkg_size=len(d), inner_files=sorted(files), sce_files=sorted(sce),
                  hdr_iro=struct.unpack_from('<I', d, 0x98)[0] if False else struct.unpack_from('>I', d, 0x98)[0])
    json.dump(params, open(os.path.join(out, 'params.json'), 'w'), indent=1)
    open(os.path.join(out, 'inner_pfs.bin'), 'wb').write(inner)
    print(json.dumps(params)[:600])

if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2])
