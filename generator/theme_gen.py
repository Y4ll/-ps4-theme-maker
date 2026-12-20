#!/usr/bin/env python3
"""Generador de temas PS4 (estaticos y animados) -> carpeta Image0 + .gp4.

Uso:
  python theme_gen.py --input foto.jpg --name "Mi Tema" --out build
  python theme_gen.py --input video.mp4 --name "Mi Tema" --out build --animated --base sample_dir
El .pkg lo construye despues PkgTool (ver workflow).
"""
import argparse, datetime, os, random, re, shutil, string, struct, subprocess, sys, tempfile
from pathlib import Path
import numpy as np
from PIL import Image, ImageEnhance, ImageFilter, ImageOps

SCENE_LIMIT = 6 * 1024 * 1024   # limite verificado en consola (CE-38196-7 si se pasa)
MAX_FRAMES = 48


# ---------- imagenes ----------
def cover(img, w, h):
    return ImageOps.fit(img.convert("RGB"), (w, h), Image.LANCZOS)


ACCENTS = {"blue": "FF1E9BFF", "gold": "FFD4AF37", "white": "FFFFFFFF", "red": "FFFF4B4B"}


def adjust_img(img, darken=0, blur=0):
    """Personalizacion: darken = % de oscurecer (0-60), blur = radio de desenfoque en px sobre un ancho de 1920."""
    img = img.convert("RGB")
    if blur > 0:
        img = img.filter(ImageFilter.GaussianBlur(blur * img.width / 1920))
    if darken > 0:
        img = ImageEnhance.Brightness(img).enhance(1 - min(darken, 60) / 100)
    return img


def save_png(img, path, w, h):
    path.parent.mkdir(parents=True, exist_ok=True)
    cover(img, w, h).save(path, "PNG")


# ---------- DXT1 / DDS ----------
def _565(c):
    return ((c[..., 0] >> 3) << 11) | ((c[..., 1] >> 2) << 5) | (c[..., 2] >> 3)


def _un565(v):
    r = (v >> 11) & 31; g = (v >> 5) & 63; b = v & 31
    return np.stack([(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)], -1).astype(np.int32)


def dxt1_encode(img):
    a = np.asarray(img.convert("RGB"), dtype=np.int32)
    h, w, _ = a.shape
    assert w % 4 == 0 and h % 4 == 0
    blocks = a.reshape(h // 4, 4, w // 4, 4, 3).transpose(0, 2, 1, 3, 4).reshape(-1, 16, 3)
    hi = _565(blocks.max(1)); lo = _565(blocks.min(1))
    c0 = np.maximum(hi, lo); c1 = np.minimum(hi, lo)       # c0 >= c1
    p0 = _un565(c0); p1 = _un565(c1)
    pal = np.stack([p0, p1, (2 * p0 + p1) // 3, (p0 + 2 * p1) // 3], 1)   # N,4,3
    d = ((blocks[:, :, None, :] - pal[:, None, :, :]) ** 2).sum(-1)       # N,16,4
    idx = d.argmin(-1).astype(np.uint32)
    bits = np.zeros(len(blocks), np.uint32)
    for i in range(16):
        bits |= idx[:, i] << (2 * i)
    out = np.empty(len(blocks), dtype=[("c0", "<u2"), ("c1", "<u2"), ("b", "<u4")])
    out["c0"] = c0; out["c1"] = c1; out["b"] = bits
    return out.tobytes()


def dds_bytes(img):
    w, h = img.size
    data = dxt1_encode(img)
    hdr = b"DDS " + struct.pack("<7I", 124, 0x81007, h, w, len(data), 0, 0) + b"\0" * 44
    hdr += struct.pack("<2I4s5I", 32, 4, b"DXT1", 0, 0, 0, 0, 0) + struct.pack("<5I", 0x1000, 0, 0, 0, 0)
    assert len(hdr) == 128
    return hdr + data


# ---------- param.sfo ----------
def build_sfo(entries):
    """entries: {key: (fmt, value, maxsize)}; fmt 's' (utf8) o 'i' (int32)."""
    keys = sorted(entries)
    ktab = b"".join(k.encode() + b"\0" for k in keys)
    ktab += b"\0" * (-len(ktab) % 4)
    koff = 20 + 16 * len(keys)
    doff = koff + len(ktab)
    index = b""; data = b""; kpos = 0
    for k in keys:
        fmt, val, mx = entries[k]
        if fmt == "i":
            raw = struct.pack("<I", val); f = 0x0404; used = 4
        else:
            raw = val.encode() + b"\0"; f = 0x0204; used = len(raw)
            assert used <= mx, f"{k} demasiado largo"
        index += struct.pack("<HHIII", kpos, f, used, mx, len(data))
        data += raw + b"\0" * (mx - len(raw))
        kpos += len(k) + 1
    return struct.pack("<4sIIII", b"\0PSF", 0x101, koff, doff, len(keys)) + index + ktab + data


def make_ids(seed=None):
    rnd = random.Random(seed)
    tid = "CUSA" + "".join(rnd.choice(string.digits) for _ in range(5))
    tail = "".join(rnd.choice(string.ascii_uppercase + string.digits) for _ in range(16))
    cid = f"UP0000-{tid}_00-{tail}"
    assert len(cid) == 36
    return cid, tid


def write_sfo(path, title, cid, tid, creator):
    path.parent.mkdir(parents=True, exist_ok=True)
    e = {
        "ATTRIBUTE": ("i", 0, 4), "CATEGORY": ("s", "ac", 4), "CONTENT_ID": ("s", cid, 48),
        "CONTENT_VER": ("s", "01.00", 8), "FORMAT": ("s", "obs", 4), "IRO_TAG": ("i", 2, 4),
        "PROVIDER": ("s", creator, 128),
        "PUBTOOLINFO": ("s", "c_date=" + datetime.date.today().strftime("%Y%m%d"), 512),
        "TITLE": ("s", title, 128), "TITLE_ID": ("s", tid, 12), "VERSION": ("s", "01.00", 8),
    }
    raw = build_sfo(e)
    assert len(raw) == 1160, len(raw)
    path.write_bytes(raw)


# ---------- theme.xml ----------
def write_theme_xml(path, label, bgm=False, accent="blue"):
    focus = ACCENTS.get(accent, ACCENTS["blue"])
    label = re.sub(r"[^A-Za-z0-9_-]", "-", label) or "Theme"
    path.write_text(f"""<?xml version="1.0" encoding="utf-8"?>
<theme>
    <format-version>4.0</format-version>
    <themecolor>0</themecolor>
    <label>{label}</label>
    <fontcolor>#FFFFFFFF</fontcolor>
    <fontshadowcolor>#FF000000</fontshadowcolor>
    <focuscolor>#{focus}</focuscolor>
    <homescreen-dimmer>#00FFFFFF</homescreen-dimmer>
    <functionscreen-dimmer>#00FFFFFF</functionscreen-dimmer>
    <titlename-dimmer>#00FFFFFF</titlename-dimmer>
    <homebgm-enable>{'True' if bgm else 'False'}</homebgm-enable>
</theme>
""", encoding="utf-8", newline="\n")


# ---------- gp4 ----------
def write_gp4(path, image0, cid):
    files = sorted(p.relative_to(image0).as_posix() for p in image0.rglob("*") if p.is_file())
    dirs = set()
    for f in files:
        parts = f.split("/")[:-1]
        for i in range(1, len(parts) + 1):
            dirs.add("/".join(parts[:i]))
    def tree(prefix):
        kids = [d for d in sorted(dirs) if (d.rsplit("/", 1)[0] if "/" in d else "") == prefix]
        s = ""
        for d in kids:
            name = d.rsplit("/", 1)[-1]
            inner = tree(d)
            s += f'<dir targ_name="{name}">{inner}</dir>' if inner else f'<dir targ_name="{name}"/>'
        return s
    ts = datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S")
    fl = "\n    ".join(f'<file targ_path="{f}" orig_path="Image0/{f}"/>' for f in files)
    path.write_text(f"""<?xml version="1.0"?>
<psproject fmt="gp4" version="1000">
  <volume>
    <volume_type>pkg_ps4_theme</volume_type>
    <volume_id>PS4VOLUME</volume_id>
    <volume_ts>{ts}</volume_ts>
    <package content_id="{cid}" passcode="{'0'*32}"/>
  </volume>
  <files img_no="0">
    {fl}
  </files>
  <rootdir>{tree("")}</rootdir>
</psproject>
""", encoding="utf-8", newline="\n")


# ---------- video / gif ----------
def is_video(p):
    return p.suffix.lower() in {".mp4", ".mov", ".mkv", ".webm", ".gif", ".avi", ".m4v"}


def extract_frames(src, n, w, h, tmp):
    probe = subprocess.run(["ffprobe", "-v", "error", "-show_entries", "format=duration", "-of",
                            "default=nw=1:nk=1", str(src)], capture_output=True, text=True)
    try:
        dur = float(probe.stdout.strip())
    except ValueError:
        dur = 0
    fps = (n / dur) if dur > 0 else 10
    vf = f"fps={fps:.6f},scale={w}:{h}:force_original_aspect_ratio=increase,crop={w}:{h}"
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", str(src), "-vf", vf, "-frames:v", str(n),
                    str(tmp / "f_%03d.png")], check=True)
    fr = sorted(tmp.glob("f_*.png"))
    if not fr:
        sys.exit("ffmpeg no pudo sacar cuadros del archivo")
    while len(fr) < n:            # rellena repitiendo el ultimo cuadro
        fr.append(fr[-1])
    return fr[:n]


# ---------- principal ----------
def build_static(img, image0):
    save_png(img, image0 / "texture/background/homescreen.png", 1920, 1080)
    save_png(img, image0 / "texture/background/functionscreen.png", 1920, 1080)
    save_png(img, image0 / "texture/preview.png", 740, 416)


def build_animated(src, base, image0, speed, w, h, darken=0, blur=0):
    base = Path(base)
    root = next((p.parent for p in base.rglob("theme.xml")), None)
    if root is None:
        sys.exit("La base (sample) no tiene theme.xml")
    shutil.copytree(root, image0, ignore=shutil.ignore_patterns(".git*", "*.md", "*.zip"))
    raf = image0 / "scene/background.raf"
    old = sorted(raf.glob("*.dds"))
    n = len(old)
    if not 1 <= n <= MAX_FRAMES:
        sys.exit(f"La base tiene {n} cuadros .dds; esperaba entre 1 y {MAX_FRAMES}")
    for f in old:
        f.unlink()
    with tempfile.TemporaryDirectory() as t:
        frames = extract_frames(src, n, w, h, Path(t))
        for i, fp in enumerate(frames):
            (raf / f"{i:02d}.dds").write_bytes(dds_bytes(adjust_img(Image.open(fp), darken, blur * w / 1920)))
        first = adjust_img(Image.open(frames[0]), darken, blur * w / 1920)
    idx = raf / "index.xml"
    txt = idx.read_text(encoding="utf-8", errors="replace")
    txt, k = re.subn(r'wait\s*=\s*"[^"]*"', f'wait="{speed}"', txt)
    idx.write_text(txt, encoding="utf-8", newline="\n")
    size = sum(p.stat().st_size for p in raf.rglob("*") if p.is_file())
    if size > SCENE_LIMIT:
        sys.exit(f"Escena de {size/1048576:.1f} MiB > 6 MiB: baja la resolucion")
    print(f"animado: {n} cuadros {w}x{h}, {k} valores wait={speed}, escena {size/1048576:.2f} MiB")
    return first


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--input", required=True)
    ap.add_argument("--name", default="Mi Tema")
    ap.add_argument("--creator", default="Y4ll")
    ap.add_argument("--out", default="build")
    ap.add_argument("--animated", action="store_true")
    ap.add_argument("--base", help="carpeta del sample de tema dinamico")
    ap.add_argument("--speed", default="0.1", help="segundos por cuadro")
    ap.add_argument("--width", type=int, default=640)
    ap.add_argument("--height", type=int, default=360)
    ap.add_argument("--darken", type=int, default=0, help="oscurecer el fondo, 0-60 (%%)")
    ap.add_argument("--blur", type=int, default=0, help="desenfoque, 0-20 (px sobre 1920)")
    ap.add_argument("--accent", default="blue", choices=sorted(ACCENTS), help="color de seleccion del tema")
    a = ap.parse_args()

    src = Path(a.input)
    out = Path(a.out)
    if out.exists():
        shutil.rmtree(out)
    image0 = out / "Image0"
    cid, tid = make_ids()
    print("Content ID:", cid)

    if a.animated:
        if not a.base:
            sys.exit("--animated necesita --base")
        first = build_animated(src, a.base, image0, a.speed, a.width, a.height, a.darken, a.blur)
        art = first
    else:
        if is_video(src) and src.suffix.lower() != ".gif":
            with tempfile.TemporaryDirectory() as t:
                art = Image.open(extract_frames(src, 1, 1920, 1080, Path(t))[0]).convert("RGB")
        else:
            art = Image.open(src)
            art.seek(0) if hasattr(art, "seek") else None
        art = adjust_img(art, a.darken, a.blur)
        build_static(art, image0)

    write_theme_xml(image0 / "theme.xml", a.name, bgm=(image0 / "sound/bgm_home.at9").exists(), accent=a.accent)
    save_png(art, image0 / "sce_sys/icon0.png", 512, 512)
    save_png(art, image0 / "sce_sys/pic1.png", 1920, 1080)
    if a.animated:
        save_png(art, image0 / "texture/preview.png", 740, 416)
    write_sfo(image0 / "sce_sys/param.sfo", a.name[:100], cid, tid, a.creator)
    write_gp4(out / "theme.gp4", image0, cid)
    (out / "content_id.txt").write_text(cid)
    print("Listo:", out)


if __name__ == "__main__":
    main()
