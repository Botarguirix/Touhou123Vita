#!/usr/bin/env python3
"""Índice de nombres de funciones del juego a partir de SokuLib (MIT, github.com/SokuDev/SokuLib).

Lee los .hpp/.cpp de una copia de SokuLib y saca cada dirección 0x4xxxxx/0x8xxxxx con su nombre:
  - llamadas "union_cast<...>(0xADDR)" dentro de un método Clase::nombre,
  - comentarios "// 0xADDR" o "//ADDR_..." junto a una declaración,
  - "static ... (0xADDR)" y punteros de función.
Cruza con las funciones de la recomp (gen/lifted.h: f_XXXXXXXX) y escribe:
  <out>/soku_names.tsv   dirección, nombre, archivo:línea, ¿existe en la recomp?
  <out>/soku_names.h     #define SOKU_NAME_<dirección> "nombre" (para que las herramientas lo usen)
La copia de SokuLib y la salida van en artifacts/ (ignorado por git).

  python tools/soku_names.py [--soku artifacts/ref/SokuLib/src] [--out artifacts/ref]
"""
from __future__ import annotations

import argparse
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SHA = "f0db93660ceb8635a1921e0ba4686fcfbd5c492311dee6ef7061b7bada16731e"
ADDR = re.compile(r"\b0x([0-9a-fA-F]{6})\b")
METHOD = re.compile(r"^\s*(?:[\w:<>\*&\s,]+?\s+)?([A-Za-z_]\w*(?:::[A-Za-z_~]\w*)+)\s*\(")
DECL = re.compile(r"([A-Za-z_~]\w*)\s*\([^;{]*\)\s*(?:const)?\s*;?\s*(?://\s*0x([0-9a-fA-F]{6}))?")


def scan(src: Path) -> dict[int, tuple[str, str]]:
    names: dict[int, tuple[str, str]] = {}
    for path in sorted(src.rglob("*")):
        if path.suffix not in (".cpp", ".hpp") or "dlls" in path.parts:
            continue
        lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
        current = None
        for n, line in enumerate(lines, 1):
            m = METHOD.match(line)
            if m and not line.strip().startswith(("//", "return")):
                current = m.group(1)
            for a in ADDR.finditer(line):
                addr = int(a.group(1), 16)
                if not (0x401000 <= addr < 0x8A0000):
                    continue
                name = None
                if "union_cast" in line or "reinterpret_cast" in line:
                    name = current
                if name is None:
                    d = DECL.search(line.split("//")[0]) if "//" in line and line.index("//") < a.start() else None
                    # comentario "// 0xADDR" tras una declaración
                    decl = re.search(r"([A-Za-z_~]\w*)\s*\(", line)
                    if decl and "//" in line and line.index("//") > decl.start():
                        name = (current.split("::")[0] + "::" if current and "::" in current and path.suffix == ".cpp" else "") + decl.group(1)
                    elif decl and n < len(lines) and path.suffix == ".hpp":
                        name = decl.group(1)
                if name and addr not in names:
                    names[addr] = (name, f"{path.relative_to(src)}:{n}")
    return names


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--soku", type=Path, default=ROOT / "artifacts/ref/SokuLib/src")
    ap.add_argument("--out", type=Path, default=ROOT / "artifacts/ref")
    args = ap.parse_args()
    if not args.soku.is_dir():
        raise SystemExit(f"falta {args.soku}: git clone --depth 1 https://github.com/SokuDev/SokuLib.git artifacts/ref/SokuLib")
    names = scan(args.soku)
    lifted = ROOT / "artifacts/recomp" / SHA / "gen/lifted.h"
    have = set()
    if lifted.exists():
        have = {int(m, 16) for m in re.findall(r"\bf_([0-9a-f]{8})\b", lifted.read_text(errors="replace"))}
    args.out.mkdir(parents=True, exist_ok=True)
    with (args.out / "soku_names.tsv").open("w", encoding="utf-8", newline="\n") as f:
        f.write("address\tname\tsource\tin_recomp\n")
        for addr in sorted(names):
            name, src = names[addr]
            f.write(f"{addr:08x}\t{name}\t{src}\t{'yes' if addr in have else 'no'}\n")
    with (args.out / "soku_names.h").open("w", encoding="utf-8", newline="\n") as f:
        for addr in sorted(names):
            f.write(f'#define SOKU_NAME_{addr:08x} "{names[addr][0]}"\n')
    print(f"{len(names)} nombres; {sum(1 for a in names if a in have)} existen como función en la recomp")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
