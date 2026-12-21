#!/usr/bin/env python3
"""Tabla de los parches de código de th123e.dll para el lifter (fase 3 de la traducción).

  python tools/th123e_lift_table.py artifacts/th123e/th123e.dll original/th123.exe
      -> artifacts/th123e/lift_table.json

En Windows, el DLL del parche inglés escribe sobre la imagen de th123.exe al cargarse
(docs/TH123E_ANALYSIS.md). En la recompilación el código ya es C, así que el lifter
genera, en cada sitio parcheado, las dos versiones: «si el parche está activo
(t123e_on), las instrucciones parcheadas; si no, las originales». Esta herramienta:

1. emula con Unicorn la parte del DllMain que instala los parches (0x6578183A a
   0x65781EB4) y anota cada escritura de sus cinco ayudantes, bucles de NOP y ramas
   incluidos (una lectura estática no los ve);
2. aplica esos bytes a una copia de la imagen y compara instrucción por instrucción;
3. agrupa los cambios en regiones alineadas a instrucciones del original y las
   clasifica.

Solo lee los binarios del usuario. La tabla (direcciones y bytes) queda en artifacts/.
"""
from __future__ import annotations

import argparse
import json
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

INSTALL_START, INSTALL_END = 0x65781830, 0x65781EB4  # tras AddFontMemResourceEx: solo los parches
HELPERS = {0x657815F0: "copy", 0x65781620: "rel32", 0x6578163E: "dword", 0x65781656: "dword", 0x6578166E: "byte"}
STDCALL_STUBS = {0x657A0874: 4}  # VirtualProtect
DLL_LO, DLL_HI = 0x65780000, 0x657C0000

# Sitios que el host ya resuelve por su cuenta o que quedan para la fase 3b.
SKIP = {
    0x40D227: "apertura de recursos: la intercepción de 0x41C080 (fase 1) ya lo hace",
    0x411C63: "juego de caracteres de CreateFontA: el host decide la fuente (fase 2)",
    0x411C75: "CreateFontA: el host decide la fuente (fase 2)",
    0x411E53: "GetGlyphOutlineA: el host usa la fuente del parche (fase 2)",
    0x411F1A: "GetGlyphOutlineA: el host usa la fuente del parche (fase 2)",
    0x4120C2: "GetGlyphOutlineA: el host usa la fuente del parche (fase 2)",
    0x41213B: "GetGlyphOutlineA: el host usa la fuente del parche (fase 2)",
    0x412130: "NOP mal puesto por el propio parche (debía ir en 0x412140): no se reproduce",
    0x40F5FF: "gancho 0x6578131A sin clasificar (fase 3b)",
    0x4129F6: "gancho 0x657813F6 sin clasificar (fase 3b)",
    0x44C91C: "gancho 0x657820F8 sin clasificar (fase 3b)",
    0x44EEA3: "bloque copiado + gancho 0x657812F4 de posición (fase 3b)",
    0x436750: "ancho proporcional, gancho 0x6578218C (fase 3b)",
    0x436791: "ancho proporcional (fase 3b)",
    0x43679A: "ancho proporcional (fase 3b)",
    0x82112A: "separador \\, de los CSV, gancho 0x65781396 (fase 3b)",
    0x82113D: "separador \\, de los CSV (fase 3b)",
}
# Inmediatos que los ganchos de fuente cambian mientras dibujan: el lifter los lee de
# t123e_rt[i] en vez de fijarlos (índice = posición en esta lista).
RUNTIME = [0x43D7AB, 0x438532, 0x4385DA, 0x4385FE]


def load_deps(deps: Path):
    sys.path.insert(0, str(deps))
    import capstone  # noqa: E402
    import pefile  # noqa: E402
    import unicorn  # noqa: E402
    import unicorn.x86_const  # noqa: E402
    return capstone, pefile, unicorn


def emulate_install(unicorn, dll) -> dict[int, int]:
    R = unicorn.x86_const
    base = dll.OPTIONAL_HEADER.ImageBase
    image = dll.get_memory_mapped_image()
    mu = unicorn.Uc(unicorn.UC_ARCH_X86, unicorn.UC_MODE_32)
    mu.mem_map(base, (len(image) + 0xFFF) & ~0xFFF)
    mu.mem_write(base, image)
    mu.mem_map(0x100000, 0x100000)
    mu.reg_write(R.UC_X86_REG_ESP, 0x1F0000)
    mu.reg_write(R.UC_X86_REG_EBP, 0x1F2000)
    writes: dict[int, int] = {}
    problems: list[str] = []

    def ret(uc, nargs=0):
        sp = uc.reg_read(R.UC_X86_REG_ESP)
        uc.reg_write(R.UC_X86_REG_EIP, struct.unpack("<I", uc.mem_read(sp, 4))[0])
        uc.reg_write(R.UC_X86_REG_ESP, sp + 4 + 4 * nargs)

    def on_code(uc, addr, size, _):
        if addr == INSTALL_END:
            uc.emu_stop()
        elif addr in HELPERS:
            eax, edx, ecx = (uc.reg_read(r) for r in (R.UC_X86_REG_EAX, R.UC_X86_REG_EDX, R.UC_X86_REG_ECX))
            kind = HELPERS[addr]
            data = (bytes([edx & 0xFF]) if kind == "byte" else struct.pack("<I", edx) if kind == "dword"
                    else struct.pack("<I", (edx - eax - 4) & 0xFFFFFFFF) if kind == "rel32"
                    else bytes(uc.mem_read(edx, ecx)))
            for i, b in enumerate(data):
                writes[eax + i] = b
            ret(uc)
        elif addr in STDCALL_STUBS:
            uc.reg_write(R.UC_X86_REG_EAX, 1)
            ret(uc, STDCALL_STUBS[addr])
        elif not (INSTALL_START <= addr < INSTALL_END):
            problems.append(f"{addr:#x}")
            uc.emu_stop()

    mu.hook_add(unicorn.UC_HOOK_CODE, on_code)
    mu.emu_start(INSTALL_START, INSTALL_END, count=500000)
    if problems:
        raise SystemExit(f"la emulación salió del instalador en {problems[0]}")
    return writes


def instruction_starts(md, image: bytes, base: int, addr: int) -> int:
    """Inicio de la instrucción del original que contiene addr (barrido por votos)."""
    from collections import Counter
    votes = Counter()
    for back in range(24, 64):
        for i in md.disasm(image[addr - back - base:addr - base + 16], addr - back):
            if i.address <= addr < i.address + i.size:
                votes[i.address] += 1
                break
    return votes.most_common(1)[0][0]


def build(capstone, pefile, unicorn, dll_path: Path, exe_path: Path) -> dict:
    dll = pefile.PE(str(dll_path))
    exe = pefile.PE(str(exe_path))
    base = exe.OPTIONAL_HEADER.ImageBase
    original = bytes(exe.get_memory_mapped_image())
    writes = emulate_install(unicorn, dll)
    patched = bytearray(original)
    code_end = max(s.VirtualAddress + s.Misc_VirtualSize for s in exe.sections if s.Characteristics & 0x20000000) + base
    data = {}
    for a, b in writes.items():
        if a < code_end:
            patched[a - base] = b
        else:
            data[a] = b
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
    # regiones: instrucciones del original tocadas por el parche, unidas si se solapan
    starts = sorted({instruction_starts(md, original, base, a) for a in writes if a < code_end})
    regions = [[s, s + next(md.disasm(original[s - base:s - base + 16], s)).size] for s in starts]

    def extend(s, e):
        """Hasta que las instrucciones parcheadas desde s terminen justo en un límite del original."""
        while True:
            at = s
            for i in md.disasm(bytes(patched[s - base:s - base + 128]), s):
                at = i.address + i.size
                if at >= e:
                    break
            if at == e:
                return e
            e += next(md.disasm(original[e - base:e - base + 16], e)).size

    # extender y unir (también las contiguas: una zona parcheada es una sola región) hasta que no cambie
    while True:
        merged = []
        for s, e in regions:
            e = extend(s, e)
            if merged and s <= merged[-1][1]:
                merged[-1][1] = extend(merged[-1][0], max(merged[-1][1], e))
            else:
                merged.append([s, e])
        if merged == regions:
            break
        regions = merged
    out, skipped = [], []
    for s, e in regions:
        reason = next((r for a, r in SKIP.items() if s <= a < e), None)
        entry = {"start": s, "end": e, "original": original[s - base:e - base].hex(),
                 "patched": bytes(patched[s - base:e - base]).hex()}
        runtime = [RUNTIME.index(a) for a in RUNTIME if s <= a < e]
        if runtime:
            entry["runtime"] = runtime[0]
        (skipped if reason else out).append({**entry, **({"skip": reason} if reason else {})})
    data_runs = []
    for a in sorted(data):
        if data_runs and a == data_runs[-1][0] + len(data_runs[-1][1]):
            data_runs[-1][1].append(data[a])
        else:
            data_runs.append([a, [data[a]]])
    return {"dll_base": dll.OPTIONAL_HEADER.ImageBase, "dll_lo": DLL_LO, "dll_hi": DLL_HI,
            "runtime_sites": RUNTIME, "regions": out, "skipped": skipped,
            "data": [{"addr": a, "bytes": bytes(b).hex()} for a, b in data_runs]}


def main() -> int:
    sys.stdout.reconfigure(encoding="utf-8")
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("dll", type=Path)
    ap.add_argument("exe", type=Path)
    ap.add_argument("--out", type=Path, default=ROOT / "artifacts/th123e/lift_table.json")
    ap.add_argument("--deps", type=Path, default=ROOT / "local/python-deps")
    a = ap.parse_args()
    capstone, pefile, unicorn = load_deps(a.deps)
    table = build(capstone, pefile, unicorn, a.dll, a.exe)
    a.out.parent.mkdir(parents=True, exist_ok=True)
    a.out.write_text(json.dumps(table, indent=1) + "\n", encoding="utf-8")
    print(f"{len(table['regions'])} regiones para el lifter, {len(table['skipped'])} omitidas, "
          f"{len(table['data'])} escrituras de datos -> {a.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
