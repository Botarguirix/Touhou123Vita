#!/usr/bin/env python3
"""Enumera los parches que th123e.dll (parche inglés v1.1a) escribe sobre th123.exe 1.10a.

  python tools/th123e_patches.py artifacts/th123e/th123e.dll path/to/th123.exe [--out artifacts/th123e]

Escribe en --out:
  patches.tsv  cada escritura: sitio en el DLL, fase (install = DllMain, runtime = dentro
               de un gancho), tipo, dirección en el exe, instrucción original, bytes
               originales y valor nuevo.
  strings.tsv  las 80 sustituciones de cadenas de la tabla del DLL (con el texto inglés;
               se queda en artifacts/, no se sube).

Cómo funciona (ver docs/TH123E_ANALYSIS.md): DllMain llama a cinco ayudantes que
escriben con VirtualProtect + memcpy. Se recorre DllMain y los ganchos y, en cada
llamada a un ayudante, se toman los últimos valores inmediatos de eax (dirección),
edx/dl (valor) y ecx (longitud). Solo lee los dos binarios del usuario.
"""
from __future__ import annotations

import argparse
import collections
import hashlib
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

DLL_SHA256 = "bb289d75c9c5eca24206543f1eec9a074d0060bb97ee41b2a766573b3ee4f3dc"
EXE_SHA256 = "f0db93660ceb8635a1921e0ba4686fcfbd5c492311dee6ef7061b7bada16731e"

# Ayudantes de escritura del DLL (VA con la base preferida 0x65780000).
HELPERS = {0x657815F0: "copy", 0x65781620: "rel32", 0x6578163E: "dword",
           0x65781656: "dword", 0x6578166E: "byte"}
DLLMAIN = 0x65781686
INSTALL_END = 0x65781EB4          # DllMain: lo anterior instala, lo posterior son los ganchos
CODE_END = 0x65782700             # fin del código propio del parche (luego vienen minizip y libpng)
STRING_TABLE = 0x657B173C         # pares (dirección en el exe, puntero a cadena inglesa)
EXE_LO, EXE_HI = 0x401000, 0x900000


def load_deps(deps: Path):
    sys.path.insert(0, str(deps))
    import capstone  # noqa: E402
    import pefile  # noqa: E402
    return capstone, pefile


def sha256(p: Path) -> str:
    return hashlib.sha256(p.read_bytes()).hexdigest()


class Image:
    def __init__(self, pefile, path: Path):
        self.pe = pefile.PE(str(path))
        self.base = self.pe.OPTIONAL_HEADER.ImageBase

    def read(self, va: int, n: int) -> bytes:
        return self.pe.get_data(va - self.base, n)

    def cstr(self, va: int) -> bytes:
        b = self.read(va, 512)
        return b[:b.index(b"\0")]


def instruction_at(md, exe: Image, addr: int) -> str:
    """Instrucción del exe que contiene addr (barrido lineal desde varios puntos, por votos)."""
    votes = collections.Counter()
    for back in range(24, 64):
        for i in md.disasm(exe.read(addr - back, back + 16), addr - back):
            if i.address <= addr < i.address + i.size:
                votes[(i.address, f"{i.mnemonic} {i.op_str}")] += 1
                break
    (ia, text), _ = votes.most_common(1)[0]
    return f"{ia:#x} {text}"


def patches(capstone, dll: Image, exe: Image) -> list[dict]:
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
    reg: dict[str, object] = {}
    out = []
    for i in md.disasm(dll.read(DLLMAIN, CODE_END - DLLMAIN), DLLMAIN):
        m = re.match(r"(e[a-d]x|[a-d]l|e[sd]i), (0x[0-9a-f]+|\d+)$", i.op_str)
        if i.mnemonic == "mov" and m:
            reg[m.group(1)] = int(m.group(2), 0)
            if m.group(1) == "edx":                  # dl es el byte bajo de edx
                reg["dl"] = reg["edx"] & 0xFF
        elif i.mnemonic == "xor" and re.match(r"(e\wx), \1$", i.op_str):
            reg[i.op_str.split(",")[0]] = 0
        elif i.mnemonic == "lea" and i.op_str.startswith("edx"):
            reg["edx"] = "local"
        if i.mnemonic == "call" and re.fullmatch(r"0x[0-9a-f]+", i.op_str):
            kind = HELPERS.get(int(i.op_str, 16))
            addr = reg.get("eax")
            if kind and isinstance(addr, int) and EXE_LO <= addr < EXE_HI:
                value = reg.get("dl") if kind == "byte" else reg.get("edx")
                length = {"rel32": 4, "dword": 4, "byte": 1}.get(kind) or reg.get("ecx")
                if kind == "rel32":     # escribe destino - (addr + 4); el byte anterior es el opcode
                    orig = exe.read(addr - 1, 5)
                else:
                    orig = exe.read(addr, length if isinstance(length, int) else 4)
                out.append({"dll_site": i.address,
                            "phase": "install" if i.address < INSTALL_END else "runtime",
                            "kind": kind, "addr": addr, "insn": instruction_at(md, exe, addr),
                            "orig": orig.hex(),
                            "value": f"{value:#x}" if isinstance(value, int) else str(value),
                            "length": length if isinstance(length, int) else ""})
        if i.mnemonic == "call" or i.mnemonic.startswith("j"):
            reg.pop("ecx", None)
    return out


def strings(dll: Image, exe: Image) -> list[dict]:
    out, k = [], STRING_TABLE
    while True:
        addr = int.from_bytes(dll.read(k, 4), "little")
        ptr = int.from_bytes(dll.read(k + 4, 4), "little")
        if not EXE_LO <= addr < EXE_HI:
            break
        old_ptr = int.from_bytes(exe.read(addr, 4), "little")
        out.append({"addr": addr, "old_ptr": old_ptr, "old_len": len(exe.cstr(old_ptr)),
                    "old": exe.cstr(old_ptr).decode("cp932", "replace"),
                    "new": dll.cstr(ptr).decode("latin-1")})
        k += 8
    return out


def main() -> int:
    sys.stdout.reconfigure(encoding="utf-8")
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("dll", type=Path)
    ap.add_argument("exe", type=Path)
    ap.add_argument("--out", type=Path, default=ROOT / "artifacts/th123e")
    ap.add_argument("--deps", type=Path, default=ROOT / "local/python-deps")
    a = ap.parse_args()
    for p, want in ((a.dll, DLL_SHA256), (a.exe, EXE_SHA256)):
        got = sha256(p)
        if got != want:
            print(f"aviso: {p} tiene SHA-256 {got[:12]}…, se esperaba {want[:12]}…", file=sys.stderr)
    capstone, pefile = load_deps(a.deps)
    dll, exe = Image(pefile, a.dll), Image(pefile, a.exe)
    rows, strs = patches(capstone, dll, exe), strings(dll, exe)
    a.out.mkdir(parents=True, exist_ok=True)
    cols = ["dll_site", "phase", "kind", "addr", "insn", "orig", "value", "length"]
    with open(a.out / "patches.tsv", "w", encoding="utf-8", newline="\n") as f:
        f.write("\t".join(cols) + "\n")
        for r in rows:
            f.write("\t".join(f"{r[c]:#x}" if c in ("dll_site", "addr") else str(r[c]) for c in cols) + "\n")
    with open(a.out / "strings.tsv", "w", encoding="utf-8", newline="\n") as f:
        f.write("addr\told_ptr\told_len\tnew_len\told\tnew\n")
        for s in strs:
            f.write(f"{s['addr']:#x}\t{s['old_ptr']:#x}\t{s['old_len']}\t{len(s['new'])}\t{s['old']!r}\t{s['new']!r}\n")
    phase = collections.Counter(r["phase"] for r in rows)
    kinds = collections.Counter(r["kind"] for r in rows)
    sites = len({r["addr"] for r in rows})
    print(f"escrituras: {len(rows)} ({phase['install']} al instalar, {phase['runtime']} en ganchos), "
          f"{sites} direcciones distintas; tipos {dict(sorted(kinds.items()))}")
    print(f"cadenas: {len(strs)} sitios, {len({s['old_ptr'] for s in strs})} cadenas originales distintas")
    print(f"escrito: {a.out / 'patches.tsv'}, {a.out / 'strings.tsv'}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
