#!/usr/bin/env python3
"""Fabrica un .rep sintético a partir de otro: cambia el mazo del jugador 1, la semilla y las
entradas (un guion igual que el de oracle_record, con los fotogramas contados desde el
primer paso con mando). Sirve para probar cartas que no salen en el mazo de Práctica.

  python native/tools/make_rep.py plantilla.rep salida.rep --deck 204,204,209,209,... --script guion.txt [--seed 123]

Disposición del archivo: ver native/src/game/replay.c. El mazo del jugador 1 empieza en el
byte 0x10 + 6 (u16 versión, 12 de cabecera, u8 personaje, u8 paleta, u32 n)."""
import argparse
import struct
from pathlib import Path

BITS = {"up": 0x01, "down": 0x02, "left": 0x04, "right": 0x08, "z": 0x10, "x": 0x20, "c": 0x40,
        "s": 0x80, "a": 0x100, "d": 0x200}


def parse_script(path: Path, length: int) -> list[int]:
    inputs = [0] * length
    for n, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        line = line.split("#")[0].strip()
        if not line:
            continue
        span, key = line.split()
        a, b = (int(x) for x in span.split("-"))
        for f in range(a, min(b, length - 1) + 1):
            inputs[f] |= BITS[key.lower()]
    return inputs


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("template", type=Path)
    ap.add_argument("out", type=Path)
    ap.add_argument("--deck", required=True, help="20 ids separados por comas")
    ap.add_argument("--script", type=Path, required=True)
    ap.add_argument("--seed", type=lambda s: int(s, 0), default=0x12345678)
    ap.add_argument("--length", type=int, default=7000, help="pasos de entrada")
    args = ap.parse_args()
    data = bytearray(args.template.read_bytes())
    assert struct.unpack_from("<H", data, 0)[0] == 0xD2
    pos = 2 + 12 + 2  # personaje y paleta
    n = struct.unpack_from("<I", data, pos)[0]
    deck = [int(x) for x in args.deck.split(",")]
    assert n == len(deck) == 20, (n, len(deck))
    for i, c in enumerate(deck):
        struct.pack_into("<H", data, pos + 4 + 2 * i, c)
    pos += 4 + 2 * n + 3  # relleno del jugador 1
    n2 = struct.unpack_from("<I", data, pos + 2)[0]  # jugador 2: personaje, paleta, n
    pos += 2 + 4 + 2 * n2  # tras su mazo
    pos += 6  # cola
    struct.pack_into("<I", data, pos, args.seed)
    inputs = parse_script(args.script, args.length)
    out = bytes(data[: pos + 4]) + struct.pack("<I", len(inputs)) + b"".join(struct.pack("<H", v) for v in inputs)
    args.out.write_bytes(out)
    print(f"{args.out}: mazo {deck}, semilla {args.seed:#x}, {len(inputs)} entradas")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
