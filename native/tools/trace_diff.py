#!/usr/bin/env python3
"""Compara dos trazas de estado por fotograma (recomp contra motor nativo).

Formato de traza (texto, una línea por fotograma, campos separados por tabuladores):

    # th123-trace 1
    frame  p1.x  p1.y  p1.vx  p1.vy  p1.action  p1.seq  p1.pose  p1.hp  p1.spirit  p2.x ...

La primera línea sin '#' es la cabecera con los nombres de columna; las dos trazas
deben compartir las columnas que se comparan (las que falten en una se ignoran y se
avisa). Los valores se comparan como texto exacto: los flotantes se escriben con
%.6g en ambos lados, o en hexadecimal (%a) si se quiere igualdad bit a bit.

    python native/tools/trace_diff.py recomp.tsv nativo.tsv [--context 3]

Sale con 0 si coinciden en todos los fotogramas comunes, 1 si difieren y 2 si hay un
error de formato. Muestra el primer fotograma que difiere y qué campos.
"""
from __future__ import annotations

import argparse
import sys


def load(path: str) -> tuple[list[str], list[list[str]]]:
    header: list[str] | None = None
    rows: list[list[str]] = []
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.rstrip("\r\n")
            if not line or line.startswith("#"):
                continue
            cells = line.split("\t")
            if header is None:
                header = cells
            else:
                rows.append(cells)
    if header is None or header[0] != "frame":
        raise ValueError(f"{path}: falta la cabecera que empieza por 'frame'")
    return header, rows


def same(x: str, y: str, tol: float) -> bool:
    if x == y:
        return True
    if tol <= 0:
        return False
    try:
        return abs(float(x) - float(y)) <= tol
    except ValueError:
        return False


def compare(a_path: str, b_path: str, context: int, out=sys.stdout, tol: float = 0.0, ignore: tuple = ()) -> int:
    ha, ra = load(a_path)
    hb, rb = load(b_path)
    common = [c for c in ha if c in hb and c != "frame" and not any(c.startswith(p) for p in ignore)]
    only = sorted(set(ha) ^ set(hb))
    if only:
        print(f"aviso: columnas solo en una traza: {', '.join(only)}", file=out)
    ia = {c: i for i, c in enumerate(ha)}
    ib = {c: i for i, c in enumerate(hb)}
    # la recomp reinicia `frame` en cada combate: se empareja por posición de línea y
    # se exige que el número de fotograma también coincida
    by_frame_b = dict(enumerate(rb))
    checked = 0
    for k, row_a in enumerate(ra):
        row_b = by_frame_b.get(k)
        if row_b is None or len(row_b) != len(hb):
            break  # traza más corta o última línea cortada
        if row_b[0] != row_a[0]:
            print(f"línea {k}: fotograma {row_a[0]} != {row_b[0]} (las trazas se desalinean)", file=out)
            return 1
        checked += 1
        diffs = [(c, row_a[ia[c]], row_b[ib[c]]) for c in common if not same(row_a[ia[c]], row_b[ib[c]], tol)]
        if diffs:
            print(f"primer fotograma distinto: {row_a[0]} ({checked} fotogramas comunes iguales antes)", file=out)
            for c, x, y in diffs:
                print(f"  {c}: {x} != {y}", file=out)
            if context:
                print("contexto (A | B):", file=out)
                for j in range(max(0, k - context), min(len(ra), k + context + 1)):
                    row, other = ra[j], by_frame_b.get(j)
                    cols = [c for c, _, _ in diffs]
                    left = " ".join(row[ia[c]] for c in cols)
                    right = " ".join(other[ib[c]] for c in cols) if other else "-"
                    print(f"  {row[0]}: {left} | {right}", file=out)
            return 1
    print(f"iguales: {checked} fotogramas comunes, {len(common)} columnas", file=out)
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("a")
    ap.add_argument("b")
    ap.add_argument("--context", type=int, default=3)
    ap.add_argument("--tol", type=float, default=0.0, help="tolerancia absoluta para valores numéricos")
    ap.add_argument("--ignore", default="", help="prefijos de columnas a no comparar, separados por comas (p. ej. p2.)")
    args = ap.parse_args()
    try:
        return compare(args.a, args.b, args.context, tol=args.tol, ignore=tuple(x for x in args.ignore.split(',') if x))
    except (OSError, ValueError, IndexError) as e:
        print(f"error: {e}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
