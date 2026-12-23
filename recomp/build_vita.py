#!/usr/bin/env python3
"""Build the Vita VPK of the recompiled game (H1: boot test).

Compiles the generated units (artifacts/recomp/<sha>/gen, from recomp/lift_all.py),
the runtime and the portable host for ARM with VitaSDK, and packs a VPK that holds
only code and the locally generated font/LiveArea assets. The user's th123.exe and
th123a/b/c.dat are read at run time from ux0:data/touhou123vita/.

  python recomp/build_vita.py                 # -> artifacts/recomp/<sha>/vita/T123Recomp.vpk
"""
from __future__ import annotations

import argparse
import hashlib
import os
import shutil
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SHA = "f0db93660ceb8635a1921e0ba4686fcfbd5c492311dee6ef7061b7bada16731e"
VITASDK = Path(os.environ.get("VITASDK", r"C:\vitasdk"))
BIN = VITASDK / "bin"
CC = BIN / "arm-vita-eabi-gcc.exe"
TITLE_ID, TITLE = "THSV12302", "Touhou12.3Vita Hisoutensoku"
VITA_LIBS = ROOT / "artifacts/vita-libs"  # zlib 1.2.3 built by third_party/vita-libs/build.ps1 (T4)
RUNTIME, HOST, VITA = ROOT / "recomp/runtime", ROOT / "recomp/host", ROOT / "recomp/vita"
# T123_VITAGL_DIR: a folder with another libvitaGL.a (Vita3K tests: one built with
# NO_SPLASHSCREEN=1, see docs/VITA3K.md); the default is the one installed in VitaSDK.
LIBS = ([f"-L{os.environ['T123_VITAGL_DIR']}"] if os.environ.get("T123_VITAGL_DIR") else []) + ["-lvitaGL", "-lvitashark", "-lSceShaccCgExt", "-lmathneon", "-ltaihen_stub", "-lSceShaccCg_stub",
        "-lSceKernelDmacMgr_stub", "-lSceGxm_stub", "-lSceCommonDialog_stub", "-lSceAppUtil_stub",
        "-lSceSysmodule_stub", "-lSceIme_stub", "-lScePvf_stub", "-lSceAppMgr_stub", "-lSceDisplay_stub", "-lSceCtrl_stub", "-lSceAudio_stub", "-lSceSysmem_stub", "-lSceLibKernel_stub", "-lSceKernelThreadMgr_stub",
        "-lSceProcessmgr_stub", "-lScePower_stub", "-lSceNet_stub", "-lSceNetCtl_stub", "-lSceNetAdhocMatching_stub", "-lScePspnetAdhoc_stub", f"-L{VITA_LIBS / 'lib'}", "-lvorbisfile", "-lvorbis", "-logg", "-lfreetype", "-lpng", "-lz", "-lstdc++", "-lpthread", "-lm", "-lgcc", "-lpthread"]


def run(cmd, **kw):
    result = subprocess.run([str(c) for c in cmd], capture_output=True, text=True, **kw)
    if result.returncode:
        raise SystemExit(f"{' '.join(map(str, cmd[:3]))} ...\n{result.stdout}\n{result.stderr[-4000:]}")
    return result


def segment_gap(elf):
    """Bytes between the end of the first LOAD segment (code) and the start of the second."""
    loads = [l.split() for l in run([BIN / "arm-vita-eabi-readelf.exe", "-lW", elf]).stdout.splitlines()
             if l.strip().startswith("LOAD")]
    (code, data) = loads[:2]
    return int(data[2], 16) - (int(code[2], 16) + int(code[5], 16))


def compile_one(task):
    src, obj, flags, deps = task
    newest = max([src.stat().st_mtime] + [d.stat().st_mtime for d in deps])
    if obj.exists() and obj.stat().st_mtime >= newest:
        return None
    r = subprocess.run([str(CC), *flags, "-c", str(src), "-o", str(obj)], capture_output=True, text=True)
    return f"{src.name}:\n{r.stderr[-3000:]}" if r.returncode else None


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    parser.add_argument("--opt", default="-O2")  # -O2 build: ~70 min cold, cached in obj-O2
    parser.add_argument("--trace-calls", action="store_true",
                        help="record guest function entries (crash reports name the last ones; slower)")
    args = parser.parse_args()
    gen = ROOT / "artifacts/recomp" / SHA / "gen"
    out = ROOT / "artifacts/recomp" / SHA / "vita"
    objs = out / ("obj" if args.opt == "-O1" else "obj" + args.opt)  # one cache per level
    objs.mkdir(parents=True, exist_ok=True)
    if not (gen / "table.c").exists():
        raise SystemExit("run recomp/lift_all.py first")

    common = ["-std=gnu11", args.opt, "-frounding-math", "-fno-strict-aliasing", f"-I{RUNTIME}"]
    if args.trace_calls:
        common.append("-DT123_TRACE_CALLS")
        objs = out / "obj-trace"
        objs.mkdir(parents=True, exist_ok=True)
    gen_flags = common + ["-w", f"-I{gen}"]
    host_flags = common + ["-Wall", "-Wno-unused-parameter", f"-I{HOST}", f"-I{VITA_LIBS / 'include'}",
                           "-DT123_PACKED_TEXTURES"]
    header = [RUNTIME / "guest.h"]
    tasks = [(s, objs / (s.stem + ".o"), gen_flags, header + [gen / "lifted.h"])
             for s in sorted(gen.glob("unit_*.c")) + [gen / "table.c"]]
    host_sources = [s for s in sorted(HOST.glob("*.c")) if s.name not in ("platform_pc.c", "audio_out_sdl.c", "profile_pc.c")]
    tasks += [(s, objs / ("host_" + s.stem + ".o"), host_flags, header + [HOST / "win32.h"])
              for s in host_sources + sorted(s for s in VITA.glob("*.c") if s.name != "glyph_none.c")
              + [RUNTIME / "guest.c"]]
    started = time.monotonic()
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        errors = [e for e in pool.map(compile_one, tasks) if e]
    if errors:
        raise SystemExit("\n".join(errors))
    compile_seconds = time.monotonic() - started

    # T123_LINK_DIR: write the ELF, eboot and VPK there and copy the VPK back. On one
    # machine ld and vita-elf-create failed with "No space left on device" / "I/O error"
    # on every C: path (66 GB free) and worked on another drive.
    link_dir = os.environ.get("T123_LINK_DIR")
    work = Path(link_dir) if link_dir else out
    work.mkdir(parents=True, exist_ok=True)
    elf, velf, self_, sfo = work / "t123.elf", work / "t123.velf", work / "eboot.bin", work / "param.sfo"
    link = [CC, "-Wl,-q", "-Wl,-z,nocopyreloc", *[t[1] for t in tasks], *LIBS, "-o", elf]
    run(link)
    # vita-elf-create appends ~4 KiB of SCE data at the end of the code segment and fails
    # ("Cannot allocate N bytes for SCE data at end of segment 0; segment 1 overlaps",
    # 0xC0000374 on Windows) when the data segment, aligned to 64 KiB, starts closer than
    # that. Then a padding block in .rodata pushes the data segment one alignment step on.
    gap = segment_gap(elf)
    if gap < 8192:
        pad_src, pad_obj = objs / "t123_pad.c", objs / "t123_pad.o"
        size = (gap - 8192) % 0x10000 or 0x10000
        pad_src.write_text(f"__attribute__((used)) const char t123_segment_pad[{size}] = {{1}};\n")
        run([CC, "-c", pad_src, "-o", pad_obj])
        run(link[:-2] + [pad_obj, "-o", elf])
        print(f"code segment {gap} bytes from the data segment: relinked with {size} bytes of padding, now {segment_gap(elf)}")
    run([BIN / "vita-elf-create.exe", elf, velf])
    run([BIN / "vita-make-fself.exe", "-c", velf, self_])
    run([BIN / "vita-mksfoex.exe", "-s", "APP_VER=00.01", "-s", f"TITLE_ID={TITLE_ID}", TITLE, sfo])
    sce_sys = out / "sce_sys"
    run([sys.executable, ROOT / "tools/make_livearea_assets.py", sce_sys])
    # Codex's art (artifacts/livearea-art/ready, not in git) replaces the placeholders
    art = ROOT / "artifacts/livearea-art/ready/sce_sys"
    extra = []
    if art.is_dir():
        shutil.copytree(art, sce_sys, dirs_exist_ok=True)
        # the Vita refuses to install a VPK whose sce_sys PNGs are not 8-bit indexed
        # (0x8010113D); Pillow writes a palette of <= 16 colours with 4 bits, so the
        # palette is padded to 256 entries
        from PIL import Image
        for png in sce_sys.rglob("*.png"):
            with Image.open(png) as im:
                q = im.convert("RGB").quantize(256)
            palette = q.getpalette()
            q.putpalette(palette + [0] * (768 - len(palette)))
            q.save(png)
        if (sce_sys / "pic0.png").exists():
            extra = ["-a", f"{sce_sys / 'pic0.png'}=sce_sys/pic0.png"]
        # full-colour boot picture (the sce_sys PNGs are 8-bit indexed); user art, not in git
        splash = art.parent / "splash.png"
        if splash.exists():
            extra += ["-a", f"{splash}=assets/splash.png"]
        # replacement game images packed into the VPK (th123e.c reads app0:assets/override
        # after the user's own <data>/override); user art, not in git
        for png in sorted((art.parent / "override").glob("*.png")):
            extra += ["-a", f"{png}=assets/override/{png.name}"]
    font = ROOT / "assets/font.rgba"
    if not font.exists():
        run([sys.executable, ROOT / "tools/font.py", ROOT / "assets"])
    # the game's GDI text (dialogue, card descriptions, results) is drawn by
    # recomp/host/glyph.c from Noto Sans Mono CJK (SIL OFL, local/fonts)
    noto = ROOT / "local/fonts/NotoSansMonoCJKjp-Regular.otf"
    glyph_font = []
    if noto.exists():
        glyph_font = ["-a", f"{noto}=assets/{noto.name}",
                      "-a", f"{ROOT / 'local/fonts/NotoCJK-OFL.txt'}=assets/NotoCJK-OFL.txt"]
    # v36: the MODS menu's 15 OFL fonts (third_party/fuentes) with their licences
    fonts_dir = ROOT / "third_party/fuentes"
    mods_fonts = []
    for ttf in sorted(fonts_dir.glob("*.ttf")):
        mods_fonts += ["-a", f"{ttf}=assets/fuentes/{ttf.name}"]
    for lic in sorted((fonts_dir / "licencias").glob("*")) + [fonts_dir / "LICENCIAS.md"]:
        if lic.is_file():
            mods_fonts += ["-a", f"{lic}=assets/fuentes/licencias/{lic.name}"]
    vpk = out / "T123Recomp.vpk"
    pack = [BIN / "vita-pack-vpk.exe", "-s", sfo, "-b", self_,
            "-a", f"{font}=assets/font.rgba",
            "-a", f"{sce_sys / 'icon0.png'}=sce_sys/icon0.png",
            "-a", f"{sce_sys / 'livearea/contents/bg.png'}=sce_sys/livearea/contents/bg.png",
            "-a", f"{sce_sys / 'livearea/contents/startup.png'}=sce_sys/livearea/contents/startup.png",
            "-a", f"{sce_sys / 'livearea/contents/template.xml'}=sce_sys/livearea/contents/template.xml",
            *extra, *glyph_font, *mods_fonts, work / vpk.name]
    run(pack)
    if work != out:
        shutil.copyfile(work / vpk.name, vpk)
    text_size = run([BIN / "arm-vita-eabi-size.exe", elf]).stdout.strip().splitlines()[-1].split()
    print(f"compiled {len(tasks)} objects in {compile_seconds:.0f} s")
    print(f"ELF text={int(text_size[0]) // 1024} KiB data={int(text_size[1]) // 1024} KiB "
          f"bss={int(text_size[2]) // 1024} KiB; eboot.bin {self_.stat().st_size // 1024} KiB")
    print(f"VPK {vpk} ({vpk.stat().st_size // 1024} KiB) sha256 "
          f"{hashlib.sha256(vpk.read_bytes()).hexdigest()}")


if __name__ == "__main__":
    main()
