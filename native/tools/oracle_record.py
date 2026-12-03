#!/usr/bin/env python3
"""Graba replays de referencia con la recomp de PC, sin nadie delante.

Arranca th123_host.exe con teclas guionizadas (T123_PRESS):
  título -> VS Com -> Reimu vs Sanae (las opciones por defecto) -> combate.
Durante el combate aplica el guion indicado. Cuando el guion acaba, repite
izquierda+Z para que el combate termine y para pasar las pantallas de resultado
y de "¿guardar replay?" (Sí). Después:

  1. copia el .rep nuevo a artifacts/replays/<nombre>.rep y la traza en vivo a
     artifacts/oracle/<nombre>.live.tsv;
  2. reproduce ese .rep desde el menú Replay con la traza activada
     (artifacts/oracle/<nombre>.tsv) y comprueba con trace_diff que coincide
     con la partida en vivo.

Guion: un archivo de texto con una pulsación por línea, "inicio-fin tecla", con los
fotogramas contados desde el comienzo del combate (fotograma presentado 1900). Las
teclas son nombres (left right up down z x c a s d) o códigos de escaneo SDL. Las
líneas que empiezan por '#' son comentarios.

  python native/tools/oracle_record.py native/tools/oracle_scripts/reimu_basico.txt
"""
from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SHA = "f0db93660ceb8635a1921e0ba4686fcfbd5c492311dee6ef7061b7bada16731e"
HOST = ROOT / "artifacts/recomp" / SHA / "host/th123_host.exe"
ORIGINAL = ROOT / "original"
MSYS = Path(r"C:\msys64\ucrt64\bin")
FIGHT_START = 1900
KEYS = {"left": 80, "right": 79, "up": 82, "down": 81, "z": 29, "x": 27, "c": 6, "a": 4, "s": 22, "d": 7}
# título (Z), 2 abajo hasta VS Com, Z; luego Z para Reimu, mazo, rival, su mazo, escenario...
MENU_VSCOM = ["900-904:29", "960-963:81", "975-978:81", "1000-1003:29"] + \
    [f"{f}-{f + 3}:29" for f in (1260, 1300, 1340, 1380, 1420, 1460)]
# título, 5 abajo hasta Práctica, Z; luego Z para Reimu, mazo, muñeco (Sanae), escenario...
MENU_PRACTICE = ["900-904:29"] + [f"{960 + 15 * i}-{963 + 15 * i}:81" for i in range(5)] + ["1060-1063:29"] +     [f"{f}-{f + 3}:29" for f in (1260, 1300, 1340, 1380, 1420, 1460, 1500)]
# título, 6 abajo hasta Replay, Z, Start Replay, primer archivo
MENU_REPLAY = ["900-904:29"] + [f"{960 + 15 * i}-{963 + 15 * i}:81" for i in range(6)] + \
    ["1070-1073:29", "1150-1153:29", "1200-1203:29"]


def parse_script(path: Path) -> tuple[list[str], int]:
    presses, last = [], 0
    for n, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        line = line.split("#", 1)[0].strip()
        if not line:
            continue
        span, key = line.split()
        a, b = (int(x) for x in span.split("-"))
        code = KEYS.get(key.lower()) if not key.isdigit() else int(key)
        if code is None or b < a:
            raise SystemExit(f"{path}:{n}: línea no válida: {line}")
        presses.append(f"{FIGHT_START + a}-{FIGHT_START + b}:{code}")
        last = max(last, FIGHT_START + b)
    return presses, last


def run_host(presses: list[str], frames: int, trace: Path, workdir: Path) -> None:
    env = dict(os.environ, PATH=f"{MSYS};{os.environ['PATH']}", T123_NOSOUND="1", T123_FRAMES=str(frames),
               T123_PRESS=",".join(presses), T123_STATE_TRACE=str(trace))
    workdir.mkdir(parents=True, exist_ok=True)
    r = subprocess.run([str(HOST), str(ORIGINAL / "th123.exe"), str(ORIGINAL)], cwd=workdir, env=env,
                       capture_output=True, text=True, timeout=3600)
    if r.returncode:
        raise SystemExit(f"th123_host.exe terminó con {r.returncode}:\n{r.stdout[-2000:]}\n{r.stderr[-2000:]}")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("script", type=Path)
    ap.add_argument("--name", help="nombre de salida (por defecto, el del guion)")
    ap.add_argument("--max-frames", type=int, default=16000, help="fotogramas presentados de la grabación")
    ap.add_argument("--deck", help="Práctica: 20 ids (coma) para el primer mazo de Reimu del perfil 1; "
                    "se restaura el perfil original al acabar")
    ap.add_argument("--practice", action="store_true",
                    help="modo Práctica (muñeco quieto): solo traza, sin .rep; las entradas van en p1.keys")
    args = ap.parse_args()
    name = args.name or args.script.stem
    if not HOST.exists():
        raise SystemExit(f"falta {HOST}: python recomp/build_host.py")
    presses, last = parse_script(args.script)
    if args.practice:
        out = ROOT / "artifacts/oracle" / f"{name}.tsv"
        profile = ORIGINAL / "profile" / "profile1p.pf"
        backup = profile.read_bytes() if args.deck else None
        try:
            if args.deck:
                import struct
                deck = [int(x) for x in args.deck.split(",")]
                assert len(deck) == 20
                pat = struct.pack("<10H", 200, 200, 200, 200, 201, 201, 208, 208, 208, 100)  # mazo de Reimu por defecto
                i = backup.find(pat)
                if i < 0:
                    raise SystemExit("no se encontró el mazo de Reimu en profile1p.pf")
                profile.write_bytes(backup[:i] + struct.pack("<20H", *deck) + backup[i + 40:])
            run_host(MENU_PRACTICE + presses, last + 120, out, ROOT / "artifacts/oracle/work")
        finally:
            if backup is not None:
                profile.write_bytes(backup)
        print(f"traza de Práctica: {out}")
        return 0
    # tras el guion: izquierda y luego Z cada 60 fotogramas (en combate son movimientos que
    # quedan en el replay; en el resultado, "Sí" a guardar)
    tail = []
    for f in range(last + 60, args.max_frames - 30, 60):
        tail += [f"{f}-{f + 3}:80", f"{f + 20}-{f + 23}:29"]
    replay_dir = ORIGINAL / "replay"
    replay_dir.mkdir(exist_ok=True)
    before = {p for p in replay_dir.rglob("*.rep")}
    started = time.time()
    oracle = ROOT / "artifacts/oracle"
    live = oracle / f"{name}.live.tsv"
    run_host(MENU_VSCOM + presses + tail, args.max_frames, live, oracle / "work")
    new = sorted((p for p in replay_dir.rglob("*.rep") if p not in before), key=lambda p: p.stat().st_mtime)
    if not new:
        raise SystemExit("no se guardó ningún replay (el combate no terminó a tiempo: sube --max-frames)")
    out_rep = ROOT / "artifacts/replays" / f"{name}.rep"
    out_rep.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(new[0], out_rep)
    for p in new:  # los replays de la grabación no se quedan en la carpeta del usuario
        p.unlink()
    for d in sorted({p.parent for p in new}, key=lambda d: -len(d.parts)):
        while d != replay_dir and d.is_dir() and not any(d.iterdir()):
            d.rmdir()
            d = d.parent
    print(f"replay: {out_rep} ({len(new)} guardados; se usa el primero)")

    # reproducción: el .rep debe ser el único archivo suelto en replay/ para ser el primero de la lista
    hidden = [p for p in replay_dir.glob("*.rep")]
    for p in hidden:
        p.rename(p.with_suffix(".rep.oculto"))
    probe = replay_dir / "0000_oracle.rep"
    shutil.copyfile(out_rep, probe)
    played = oracle / f"{name}.tsv"
    try:
        run_host(MENU_REPLAY, args.max_frames, played, oracle / "work")
    finally:
        probe.unlink()
        for p in hidden:
            p.with_suffix(".rep.oculto").rename(p)
    sys.path.insert(0, str(Path(__file__).parent))
    import trace_diff
    rc = trace_diff.compare(str(played), str(live), 0)
    print(f"traza: {played} ({time.time() - started:.0f} s en total)")
    return rc


if __name__ == "__main__":
    sys.exit(main())
