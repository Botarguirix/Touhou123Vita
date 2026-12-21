#!/usr/bin/env python3
"""Resumen de rendimiento de un recomp-trace.log de la Vita, a partir de la primera
carga de personajes o escenario: ventanas de 10 s (pasos, fotogramas dibujados, KiB de
texturas en la GPU), pasos largos y subidas de texturas.

  python tools/trace_fight_summary.py artifacts/vita-traces/base_main.log [más trazas]
"""
import re
import sys


def summary(path):
    lines = open(path, encoding="utf-8", errors="replace").read().splitlines()
    stage_at = next((i for i, l in enumerate(lines) if "resource data/stage" in l or "# set-action" in l), None)
    hb = []
    for i, l in enumerate(lines):
        m = re.match(r"# heartbeat: frame (\d+), (\d+) steps and (\d+) frames drawn.*textures (\d+) KiB on the GPU", l)
        if m:
            hb.append((i, *map(int, m.groups())))
    longs = [(i, int(m.group(1))) for i, l in enumerate(lines)
             if (m := re.match(r"# long step: (\d+) us", l))]
    ups = [(i, int(m.group(1)), int(m.group(2))) for i, l in enumerate(lines)
           if (m := re.match(r"# texture uploads: (\d+) in (\d+) ms", l))]
    print(f"== {path}")
    if stage_at is None:
        print("  sin carga de escenario")
        return
    fight = [h for h in hb if h[0] > stage_at]
    print("  ventanas tras la carga (frame pasos/dibujados GPU KiB):")
    print("   ", "; ".join(f"{f} {s}/{d} {t}" for _, f, s, d, t in fight))
    full = [h for h in fight if h[2] >= 590]
    if full:
        steps, drawn = sum(h[2] for h in full), sum(h[3] for h in full)
        print(f"  ventanas completas (>=590 pasos): {len(full)}, dibujado {drawn}/{steps} = {100 * drawn / steps:.1f} %")
    fl = [d for i, d in longs if i > stage_at]
    print(f"  pasos largos tras la carga: {len(fl)}, peores {sorted(fl, reverse=True)[:5]} us")
    fu = [(n, ms) for i, n, ms in ups if i > stage_at]
    print(f"  subidas tras la carga: {sum(n for n, _ in fu)} en {sum(ms for _, ms in fu)} ms")


for p in sys.argv[1:]:
    summary(p)
