#!/usr/bin/env python3
"""Build del motor nativo (fase 0).

  python native/build.py pc     # -> artifacts/native/pc/th123native.exe (gcc de msys64 + SDL2)
  python native/build.py vita   # -> artifacts/native/vita/T123Native.vpk (VitaSDK + vitaGL)

El VPK solo lleva código y los recursos de LiveArea generados localmente; los DAT se
leen en tiempo de ejecución de ux0:data/touhou123vita/.
"""
from __future__ import annotations

import argparse
import hashlib
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
NATIVE = ROOT / "native"
SRC = NATIVE / "src"
COMMON = ["main.c", "plat/log.c", "audio/mixer.c", "gfx/gfx_gl.c", "gfx/dxt.c",
          "res/resources.c", "res/pattern.c", "res/animation.c",
          "game/battle.c", "game/replay.c", "game/charview.c", "game/input.c", "game/rng.c"]
VITASDK = Path(os.environ.get("VITASDK", r"C:\vitasdk"))
MSYS = Path(r"C:\msys64\ucrt64\bin")
TITLE_ID, TITLE = "THNT12300", "Touhou 12.3 nativo (F0)"
VITA_LIBS = ["-lvitaGL", "-lvitashark", "-lSceShaccCgExt", "-lmathneon", "-ltaihen_stub", "-lSceShaccCg_stub",
             "-lSceKernelDmacMgr_stub", "-lSceGxm_stub", "-lSceCommonDialog_stub", "-lSceAppUtil_stub",
             "-lSceSysmodule_stub", "-lSceIme_stub", "-lSceAppMgr_stub", "-lSceDisplay_stub", "-lSceCtrl_stub",
             "-lSceAudio_stub", "-lSceSysmem_stub", "-lSceLibKernel_stub", "-lSceKernelThreadMgr_stub",
             "-lSceProcessmgr_stub", "-lScePower_stub", "-lstdc++", "-lpthread", "-lm", "-lgcc"]


def run(cmd, env=None):
    r = subprocess.run([str(c) for c in cmd], capture_output=True, text=True, env=env)
    if r.returncode:
        raise SystemExit(f"{' '.join(map(str, cmd[:4]))} ...\n{r.stdout}\n{r.stderr[-6000:]}")
    if r.stderr.strip():
        print(r.stderr.strip())
    return r


def build_pc(opt: str) -> None:
    out = ROOT / "artifacts/native/pc"
    out.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, PATH=f"{MSYS};{os.environ['PATH']}")
    exe = out / "th123native.exe"
    run([MSYS / "gcc.exe", "-std=gnu11", opt, "-g", "-Wall", "-Wextra", "-Wno-unused-parameter",
         *[SRC / s for s in COMMON + ["plat/plat_sdl.c"]],
         "-lmingw32", "-lSDL2", "-lopengl32", "-lpthread", "-lm", "-o", exe], env=env)
    for dll in ("SDL2.dll", "libwinpthread-1.dll"):
        if (MSYS / dll).exists():
            shutil.copyfile(MSYS / dll, out / dll)
    print(f"PC: {exe}")


def build_vita(opt: str) -> None:
    if opt == "-O2":
        opt = "-O3"  # con -O2 vita-elf-create se cuelga (0xC0000374) al leer las reubicaciones de este ELF
    out = ROOT / "artifacts/native/vita"
    out.mkdir(parents=True, exist_ok=True)
    b = VITASDK / "bin"
    elf, velf, eboot, sfo = out / "th123native.elf", out / "th123native.velf", out / "eboot.bin", out / "param.sfo"
    run([b / "arm-vita-eabi-gcc.exe", "-std=gnu11", opt, "-Wall", "-Werror=format", "-Wno-unused-parameter",
         "-mcpu=cortex-a9", "-mfpu=neon", "-Wl,-q", "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
         *[SRC / s for s in COMMON + ["plat/plat_vita.c"]], *VITA_LIBS, "-o", elf])
    run([b / "vita-elf-create.exe", elf, velf])
    run([b / "vita-make-fself.exe", "-s", velf, eboot])
    run([b / "vita-mksfoex.exe", "-s", "APP_VER=00.01", "-s", f"TITLE_ID={TITLE_ID}", TITLE, sfo])
    sce = out / "sce_sys"
    run([sys.executable, ROOT / "tools/make_livearea_assets.py", sce])
    vpk = out / "T123Native.vpk"
    run([b / "vita-pack-vpk.exe", "-s", sfo, "-b", eboot,
         "-a", f"{sce / 'icon0.png'}=sce_sys/icon0.png",
         "-a", f"{sce / 'livearea/contents/bg.png'}=sce_sys/livearea/contents/bg.png",
         "-a", f"{sce / 'livearea/contents/startup.png'}=sce_sys/livearea/contents/startup.png",
         "-a", f"{sce / 'livearea/contents/template.xml'}=sce_sys/livearea/contents/template.xml",
         vpk])
    print(f"Vita: {vpk} ({vpk.stat().st_size // 1024} KiB) sha256 {hashlib.sha256(vpk.read_bytes()).hexdigest()}")


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("target", choices=["pc", "vita", "all"])
    ap.add_argument("--opt", default="-O2")
    a = ap.parse_args()
    if a.target in ("pc", "all"):
        build_pc(a.opt)
    if a.target in ("vita", "all"):
        build_vita(a.opt)


if __name__ == "__main__":
    main()
