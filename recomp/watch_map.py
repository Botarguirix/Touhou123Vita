#!/usr/bin/env python3
"""Traduce las líneas "# watch" de una traza del host de vigilancia a instrucciones del juego.

El host de vigilancia (python recomp/build_host.py --watch, con T123_WATCH) anota cada
escritura en los campos vigilados del P2 con la dirección del host que la hizo. Este
script la pasa por addr2line (unit_*.c:línea) y busca la etiqueta L_<dirección> anterior
del código generado: esa es la instrucción x86 original. Imprime una línea por escritura:

  paso  EIP  función  P2+offset  valor  instrucción

  python recomp/watch_map.py artifacts/oracle/watch_505corto.tsv
"""
from __future__ import annotations

import argparse
import re
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SHA = "f0db93660ceb8635a1921e0ba4686fcfbd5c492311dee6ef7061b7bada16731e"
EXE = ROOT / "artifacts/recomp" / SHA / "host-watch/th123_host.exe"
BIN = Path(r"C:\msys64\ucrt64\bin")
LABEL = re.compile(r"^L_([0-9a-f]{8}): /\* (.*) \*/")
FUNC = re.compile(r"^(?:static )?void (f_[0-9a-f]{8})\(")


def symbol(name: str) -> int:
    out = subprocess.run([str(BIN / "nm.exe"), str(EXE)], capture_output=True, text=True).stdout
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[2] == name:
            return int(parts[0], 16)
    raise SystemExit(f"{name} no está en {EXE}")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("trace", type=Path)
    args = ap.parse_args()
    hits, anchor = [], None
    for line in args.trace.read_text(encoding="utf-8", errors="replace").splitlines():
        if line.startswith("# watch anchor"):
            anchor = int(line.rsplit("=", 1)[1], 16)
        elif line.startswith("# watch frame"):
            f = dict(kv.split("=", 1) for kv in line.split()[4:] if "=" in kv)
            hits.append((int(line.split()[3]), int(f["pc"], 16), line.split()[5], f["v"], f.get("f", "")))
    if not hits:
        print("sin escrituras vigiladas")
        return 1
    if anchor is None:
        raise SystemExit("falta la línea '# watch anchor'")
    delta = symbol("guest_watch_at") - anchor
    pcs = sorted({h[1] for h in hits})
    # pc es la dirección de retorno: la llamada está justo antes
    # -i -a: con las funciones en línea (wr32 de guest.h) la última línea de cada bloque
    # es el código generado que las llamó
    raw = subprocess.run([str(BIN / "addr2line.exe"), "-i", "-a", "-e", str(EXE)] + [hex(p + delta - 1) for p in pcs],
                         capture_output=True, text=True).stdout.splitlines()
    out = []
    for l in raw:
        if l.startswith("0x"):
            out.append("")
        elif out:
            out[-1] = l
    where, cache = {}, {}
    for pc, loc in zip(pcs, out):
        m = re.match(r"(.*):(\d+)", loc.strip())
        eip = func = insn = "?"
        if m and Path(m.group(1)).exists():
            src = Path(m.group(1))
            lines = cache.setdefault(src, src.read_text(encoding="utf-8", errors="replace").splitlines())
            for i in range(int(m.group(2)) - 1, -1, -1):
                lm = LABEL.match(lines[i])
                if lm and eip == "?":
                    eip, insn = lm.group(1), lm.group(2)
                fm = FUNC.match(lines[i])
                if fm:
                    func = fm.group(1)
                    break
        where[pc] = (eip, func, insn, loc.strip())
    for step, pc, field, v, fv in hits:
        eip, func, insn, loc = where[pc]
        print(f"{step}\t{eip}\t{func}\t{field}\t{v}\t{fv}\t{insn}" + ("" if eip != "?" else f"\t({loc})"))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
