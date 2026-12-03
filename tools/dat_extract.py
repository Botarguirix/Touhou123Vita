#!/usr/bin/env python3
"""Vuelca todos los archivos de los DAT del juego y escribe un catálogo de formatos.

Lee original/*.dat (th123a/b/c/e y th105a/b), descifra cada entrada (XOR con
(offset >> 1) | 0x23) y la escribe en artifacts/dat/<dat>/<ruta>. Los .cv0 (texto)
y .cv1 (CSV) se descifran además a <ruta>.txt / <ruta>.csv (XOR con clave 0x8b que
suma 0x71, y la suma crece 0x95 cada byte; ver docs/NATIVE_F2.md). Al final escribe
artifacts/dat/catalogo.json y artifacts/dat/CATALOGO.md: archivos por extensión y
carpeta, tamaños y si el motor ya sabe leer cada formato.

Nada de esto va a git: la salida es contenido comercial y queda en artifacts/.

  python tools/dat_extract.py [--dat-dir original] [--out artifacts/dat]
"""
from __future__ import annotations

import argparse
import json
import sys
from collections import Counter, defaultdict
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
from extract_pat_pose_metadata import entries_from_dat  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]

# lo que sabemos de cada formato (extensión -> descripción, ¿lo lee el motor nativo?)
FORMATS = {
    ".pat": ("animaciones, poses, cajas y datos de ataque de personajes y objetos", "sí (native/src/res/pattern.c)"),
    ".cv2": ("imagen (paleta o color directo)", "sí (t123_bitmap_decode)"),
    ".pal": ("paleta de 256 colores", "sí"),
    ".cv0": ("texto cifrado: guiones de historia, diálogos, listas", "descifrado aquí; intérprete pendiente"),
    ".cv1": ("CSV cifrado: tablas de datos (cartas, escenarios, efectos)", "descifrado aquí; uso parcial (costes de cartas)"),
    ".ogg": ("música (BGM)", "sí (audio)"),
    ".wav": ("efectos de sonido", "sí (audio)"),
    ".cv3": ("efecto de sonido (WAV con cabecera propia)", "sin comprobar en el motor nativo"),
    ".psd": ("imagen de Photoshop sobrante en el DAT", "no hace falta"),
    ".sfl": ("datos de bucle de música", "sin comprobar"),
    ".dat": ("datos binarios varios", "sin comprobar"),
    ".bmp": ("imagen BMP", "sin comprobar"),
    ".png": ("imagen PNG", "sin comprobar"),
}


XOR_TABLES = [bytes(b ^ k for b in range(256)) for k in range(256)]


def decrypt_cv(data: bytes) -> bytes:
    out = bytearray(len(data))
    key, step = 0x8B, 0x71
    for i, b in enumerate(data):
        out[i] = b ^ key
        key = (key + step) & 0xFF
        step = (step + 0x95) & 0xFF
    return bytes(out)


def extract(dat: Path, out_root: Path) -> list[dict]:
    entries = entries_from_dat(dat)
    blob = dat.read_bytes()
    rows = []
    for name, (offset, size) in sorted(entries.items()):
        key = ((offset >> 1) | 0x23) & 0xFF
        raw = blob[offset:offset + size].translate(XOR_TABLES[key])
        rel = Path(*name.replace("\\", "/").split("/"))
        dest = out_root / dat.stem / rel
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(raw)
        ext = rel.suffix.lower()
        if ext in (".cv0", ".cv1"):
            dest.with_suffix(".txt" if ext == ".cv0" else ".csv").write_bytes(decrypt_cv(bytes(raw)))
        rows.append({"dat": dat.name, "path": name, "ext": ext or "(sin)", "bytes": size,
                     "folder": "/".join(name.replace("\\", "/").split("/")[:2])})
    return rows


def write_catalog(rows: list[dict], out_root: Path) -> None:
    (out_root / "catalogo.json").write_text(json.dumps(rows, ensure_ascii=False, indent=1), encoding="utf-8")
    by_ext = Counter(r["ext"] for r in rows)
    bytes_ext = Counter()
    for r in rows:
        bytes_ext[r["ext"]] += r["bytes"]
    by_dat = Counter(r["dat"] for r in rows)
    by_folder: dict[str, Counter] = defaultdict(Counter)
    for r in rows:
        by_folder[r["folder"]][r["ext"]] += 1
    lines = ["# Catálogo de los DAT", "", f"{len(rows)} archivos en {len(by_dat)} DAT.", "",
             "## Por DAT", "", "| DAT | Archivos |", "|---|---|"]
    lines += [f"| {d} | {n} |" for d, n in sorted(by_dat.items())]
    lines += ["", "## Por formato", "", "| Extensión | Archivos | MiB | Contenido | ¿Lo lee el motor? |", "|---|---|---|---|---|"]
    for ext, n in by_ext.most_common():
        desc, known = FORMATS.get(ext, ("sin identificar", "no"))
        lines.append(f"| {ext} | {n} | {bytes_ext[ext] / 1048576:.1f} | {desc} | {known} |")
    lines += ["", "## Por carpeta (dos primeros niveles)", "", "| Carpeta | Formatos |", "|---|---|"]
    for folder in sorted(by_folder):
        lines.append(f"| {folder} | " + ", ".join(f"{e} ×{n}" for e, n in by_folder[folder].most_common()) + " |")
    # guiones de historia: comandos "Nombre:" al principio de línea en scenario/*.cv0
    commands: Counter = Counter()
    scripts = 0
    for txt in sorted(out_root.glob("*/data/scenario/**/*.txt")):
        scripts += 1
        for line in txt.read_bytes().decode("cp932", "replace").splitlines():
            head = line.split(":", 1)[0]
            if ":" in line and head.isascii() and head.isalpha():
                commands[head] += 1
    lines += ["", f"## Comandos de los guiones de historia ({scripts} archivos)", "",
              "Texto plano tras descifrar los .cv0 de data/scenario: una orden por línea con la forma Nombre:args;",
              "el texto de los diálogos va entre órdenes y acaba en \.", "", "| Orden | Usos |", "|---|---|"]
    lines += [f"| {c} | {n} |" for c, n in commands.most_common()]
    (out_root / "CATALOGO.md").write_text("\n".join(lines) + "\n", encoding="utf-8")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--dat-dir", type=Path, default=ROOT / "original")
    ap.add_argument("--out", type=Path, default=ROOT / "artifacts/dat")
    args = ap.parse_args()
    dats = sorted(p for p in args.dat_dir.glob("*.dat") if p.stem.lower().startswith(("th123", "th105")))
    if not dats:
        raise SystemExit(f"no hay DAT en {args.dat_dir}")
    rows = []
    for dat in dats:
        try:
            part = extract(dat, args.out)
        except (ValueError, UnicodeDecodeError) as e:  # th123e.dat (parche inglés) usa otro formato
            print(f"{dat.name}: no se pudo leer con el formato de th123a ({e.__class__.__name__}); se omite")
            continue
        print(f"{dat.name}: {len(part)} archivos")
        rows += part
    write_catalog(rows, args.out)
    print(f"catálogo: {args.out / 'CATALOGO.md'}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
