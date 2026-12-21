#!/usr/bin/env python3
"""Lista las entradas de th123e.dat (parche inglés th123e v1.1a) y escribe un índice.

  python tools/th123e_dat.py artifacts/th123e/th123e.dat [--json artifacts/th123e/index.json]

th123e.dat es un ZIP sin cifrar (deflate o almacenado). Los nombres son la ruta del
recurso del juego con '/' cambiado por '_' y .cv2 escrito como .png (ver
recomp/host/th123e.c). Solo lee el archivo del usuario; no extrae nada.
"""
from __future__ import annotations

import argparse
import collections
import json
import sys
import zipfile
from pathlib import Path

KINDS = {
    "png": "imagen (el juego la pide como .cv2)",
    "cv0": "guion de historia (texto cifrado)",
    "cv1": "tabla CSV (texto cifrado)",
    "dat": "disposición de menú",
    "pat": "patrón de animación",
    "ttf": "fuente TrueType (la registra el DLL; no es un recurso del juego)",
}


def read_index(path: Path) -> list[dict]:
    with zipfile.ZipFile(path) as z:
        out = []
        for i in z.infolist():
            if i.is_dir():
                continue
            ext = i.filename.rsplit(".", 1)[-1].lower() if "." in i.filename else ""
            out.append({"name": i.filename, "kind": ext, "size": i.file_size,
                        "stored": i.compress_size, "method": i.compress_type})
    out.sort(key=lambda e: e["name"])
    return out


def summary(entries: list[dict]) -> dict:
    count, size = collections.Counter(), collections.Counter()
    for e in entries:
        count[e["kind"]] += 1
        size[e["kind"]] += e["size"]
    return {"entries": len(entries),
            "by_kind": {k: {"count": count[k], "bytes": size[k], "what": KINDS.get(k, "")} for k in sorted(count)},
            "game_resources": sum(n for k, n in count.items() if k != "ttf")}


def main() -> int:
    sys.stdout.reconfigure(encoding="utf-8")
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("dat", type=Path)
    ap.add_argument("--json", type=Path, help="escribe el índice completo en este archivo")
    a = ap.parse_args()
    entries = read_index(a.dat)
    s = summary(entries)
    print(f"{s['entries']} entradas, {s['game_resources']} recursos del juego")
    for k, v in s["by_kind"].items():
        print(f"  {k:4} {v['count']:4}  {v['bytes']:9} bytes  {v['what']}")
    if a.json:
        a.json.parent.mkdir(parents=True, exist_ok=True)
        a.json.write_text(json.dumps({"summary": s, "entries": entries}, ensure_ascii=False, indent=1) + "\n",
                          encoding="utf-8")
        print(f"índice: {a.json}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
