#!/usr/bin/env python3
"""Captura una partida jugada a mano en Práctica contra el original (recomp de PC).

Arranca th123_host.exe, navega solo por los menús hasta el combate de Práctica (Reimu contra el muñeco)
y suelta el control: juegas con el teclado hasta que cierres la ventana o se acaben los fotogramas.
La traza (artifacts/oracle/<nombre>.tsv) guarda el estado de ambos personajes y tus teclas (p1.keys)
en cada fotograma, así que sirve para comparar con el motor nativo (simcheck.sh) tal cual.

  python native/tools/oracle_manual.py nombre [--frames 36000] [--deck 20 ids]
Teclas del juego: flechas, Z (A), X (B), C (C), D (usar carta), A (cambiar carta).
"""
import argparse, os, struct, subprocess, sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parent))
import oracle_record as o

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("name")
    ap.add_argument("--frames", type=int, default=36000, help="fotogramas presentados (60 por segundo; el combate empieza hacia el 1900)")
    ap.add_argument("--deck")
    a = ap.parse_args()
    out = o.ROOT / "artifacts/oracle" / f"{a.name}.tsv"
    profile = o.ORIGINAL / "profile" / "profile1p.pf"
    backup = profile.read_bytes() if a.deck else None
    try:
        if a.deck:
            deck = [int(x) for x in a.deck.split(",")]
            assert len(deck) == 20
            pat = struct.pack("<10H", 200, 200, 200, 200, 201, 201, 208, 208, 208, 100)
            i = backup.find(pat)
            if i < 0:
                raise SystemExit("no se encontró el mazo de Reimu en profile1p.pf")
            profile.write_bytes(backup[:i] + struct.pack("<20H", *deck) + backup[i + 40:])
        env = dict(os.environ, PATH=f"{o.MSYS};{os.environ['PATH']}", T123_FRAMES=str(a.frames),
                   T123_PRESS=",".join(o.MENU_PRACTICE), T123_STATE_TRACE=str(out))
        work = o.ROOT / "artifacts/oracle/work"; work.mkdir(parents=True, exist_ok=True)
        subprocess.run([str(o.HOST), str(o.ORIGINAL / "th123.exe"), str(o.ORIGINAL)], cwd=work, env=env)
    finally:
        if backup is not None:
            profile.write_bytes(backup)
    print(f"traza: {out}")

if __name__ == "__main__":
    main()
