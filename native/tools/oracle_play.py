#!/usr/bin/env python3
"""Reproduce un .rep en la recomp (menú Replay) y escribe la traza de estado en
artifacts/oracle/<nombre>.tsv. Como oracle_record.py pero sin grabar antes.

  python native/tools/oracle_play.py artifacts/replays/sintetico.rep [--name x] [--frames 12000]"""
import argparse
import shutil
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
import oracle_record as orc  # noqa: E402


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("rep", type=Path)
    ap.add_argument("--name")
    ap.add_argument("--frames", type=int, default=12000)
    args = ap.parse_args()
    name = args.name or args.rep.stem
    replay_dir = orc.ORIGINAL / "replay"
    replay_dir.mkdir(exist_ok=True)
    hidden = list(replay_dir.glob("*.rep"))
    for p in hidden:
        p.rename(p.with_suffix(".rep.oculto"))
    probe = replay_dir / "0000_oracle.rep"
    shutil.copyfile(args.rep, probe)
    out = orc.ROOT / "artifacts/oracle" / f"{name}.tsv"
    try:
        orc.run_host(orc.MENU_REPLAY, args.frames, out, orc.ROOT / "artifacts/oracle/work")
    finally:
        probe.unlink()
        for p in hidden:
            p.with_suffix(".rep.oculto").rename(p)
    print(f"traza: {out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
