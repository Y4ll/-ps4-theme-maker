#!/usr/bin/env python3
"""Lee el pedido de tema y lo deja en GITHUB_ENV para los pasos siguientes del workflow.

Orden de prioridad:
  1. inputs/pedido.json (lo escribe la app de la PS4 con el token de GitHub).
  2. Variables RUN_* (workflow_dispatch manual desde Actions).
  3. Valores de prueba (inputs/ejemplo.png).

pedido.json: {"id","name","kind":"static|animated","speed","darken","blur","accent","file" | "url"}
Si trae "url", se baja aqui (solo https, maximo 40 MB).
"""
import json, os, re, subprocess, sys
from pathlib import Path

ALLOWED_KIND = {"static", "animated"}
ALLOWED_ACCENT = {"blue", "gold", "white", "red"}
MAX_BYTES = 40 * 1024 * 1024


def clean_name(s, default):
    s = re.sub(r"[^A-Za-z0-9 _-]", "", str(s or "")).strip()[:40]
    return s or default


def num(v, lo, hi, default):
    try:
        return max(lo, min(hi, int(float(v))))
    except (TypeError, ValueError):
        return default


def speed_ok(v, default="0.1"):
    try:
        f = float(v)
    except (TypeError, ValueError):
        return default
    return str(round(max(0.016, min(1.0, f)), 4))


def download(url, dest_dir):
    if not re.fullmatch(r"https://[A-Za-z0-9._~:/?#@!$&'()*+,;=%-]{4,400}", url):
        sys.exit("URL no valida (solo https y sin comillas)")
    dest_dir.mkdir(parents=True, exist_ok=True)
    ext = os.path.splitext(url.split("?")[0])[1].lower()
    if ext not in {".jpg", ".jpeg", ".png", ".webp", ".gif", ".mp4", ".mov", ".webm"}:
        ext = ".jpg"
    dest = dest_dir / f"descarga{ext}"
    subprocess.run(["curl", "-fsSL", "--max-time", "120", "--max-filesize", str(MAX_BYTES),
                    "-A", "Mozilla/5.0 ThemeStudio", "-o", str(dest), url], check=True)
    if dest.stat().st_size < 1000:
        sys.exit("La descarga es demasiado pequena: no parece una imagen")
    return str(dest)


def main():
    req = {}
    src = "manual"
    pedido = Path("inputs/pedido.json")
    if pedido.exists() and os.environ.get("GITHUB_EVENT_NAME") == "push":
        req = json.loads(pedido.read_text(encoding="utf-8"))
        src = "app"
    else:
        req = {
            "file": os.environ.get("RUN_FILE", ""),
            "name": os.environ.get("RUN_NAME", ""),
            "kind": os.environ.get("RUN_KIND", ""),
            "speed": os.environ.get("RUN_SPEED", ""),
            "darken": os.environ.get("RUN_DARKEN", ""),
            "blur": os.environ.get("RUN_BLUR", ""),
            "accent": os.environ.get("RUN_ACCENT", ""),
        }

    kind = req.get("kind") if req.get("kind") in ALLOWED_KIND else "static"
    accent = req.get("accent") if req.get("accent") in ALLOWED_ACCENT else "blue"
    name = clean_name(req.get("name"), "Tema Prueba")
    rid = re.sub(r"[^A-Za-z0-9]", "", str(req.get("id") or ""))[:24]

    if req.get("url"):
        in_file = download(str(req["url"]), Path("inputs/descargas"))
    else:
        in_file = str(req.get("file") or "inputs/ejemplo.png")
        if ".." in in_file or in_file.startswith("/") or not in_file.startswith("inputs/"):
            sys.exit("Ruta de archivo no permitida (debe estar dentro de inputs/)")
    if not Path(in_file).exists():
        sys.exit(f"No existe el archivo {in_file}")

    out = {
        "IN_FILE": in_file, "IN_NAME": name, "IN_KIND": kind, "IN_ID": rid, "IN_ACCENT": accent,
        "IN_SPEED": speed_ok(req.get("speed")),
        "IN_DARKEN": str(num(req.get("darken"), 0, 60, 0)),
        "IN_BLUR": str(num(req.get("blur"), 0, 20, 0)),
        "IN_SRC": src,
    }
    with open(os.environ["GITHUB_ENV"], "a", encoding="utf-8") as f:
        for k, v in out.items():
            f.write(f"{k}={v}\n")
    print("Pedido:", json.dumps(out, ensure_ascii=False))


if __name__ == "__main__":
    main()
