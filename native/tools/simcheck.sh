#!/bin/sh
# compila sim y compara la simulación nativa con una traza de la recomp: simcheck.sh traza.tsv
# con la variable PUPPET=1 el rival (P2) se toma de la traza, se trata como VS (sin relleno de Práctica)
# y no se comparan sus columnas: sirve para comprobar cómo recibe golpes Reimu de un rival real
cd "$(dirname "$0")/../.." || exit 1
PATH=/c/msys64/ucrt64/bin:$PATH gcc -O1 -Wall -o artifacts/native/pc/sim.exe native/tools/sim.c native/src/game/battle.c native/src/game/replay.c native/src/game/input.c native/src/game/rng.c native/src/res/*.c -lm || exit 1
if [ -n "$PUPPET" ]; then export NT_PUPPET=1 NT_VS=1; IGN="--ignore p2."; fi
artifacts/native/pc/sim.exe --keys "$1" "${1%.tsv}.native.tsv" || exit 1
"$LOCALAPPDATA/Programs/Python/Python312/python.exe" native/tools/trace_diff.py "$1" "${1%.tsv}.native.tsv" --context 3 --tol 0.01 $IGN | grep -v "^aviso"
