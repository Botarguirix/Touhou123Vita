#!/bin/bash
# Barrido del plantel en la Vita (vita-agent): para cada posición de la selección de
# personaje, una ejecución limpia del juego -> Práctica -> ese personaje contra el muñeco
# en Hakurei Shrine -> ~45 s de entradas variadas -> captura -> cierre -> trace apartado.
# Práctica no termina sola, así que las entradas nunca llegan a los menús.
#   tools/vita_roster_sweep.sh <etiqueta> [desde] [hasta]   (posiciones 0..19 desde Reimu)
# Resultado: build/capturas/<etiqueta>_NN_{sel,pelea}.jpg y artifacts/vita-traces/<etiqueta>_NN.log
set -u
cd "$(dirname "$0")/.."
TAG="$1"; FROM="${2:-0}"; TO="${3:-19}"
P=$(pwd -W 2>/dev/null || pwd); d=${P:0:1}; W="/mnt/${d,,}${P:2}"
PASOS="../_VitaComun/herramientas/vita/vita_pasos.sh"
DATA=ux0:data/touhou123vita
st() { grep -o '"status":"[a-z_]*"' | head -1; }
mkdir -p artifacts/vita-traces build/capturas
for k in $(seq "$FROM" "$TO"); do
  n=$(printf %02d "$k")
  bash tools/va.sh app launch THSV12302 | st >/dev/null
  sleep 55
  rights=""; for i in $(seq 1 "$k"); do rights="$rights RIGHT"; done
  bash "$PASOS" . CROSS w3 DOWN DOWN DOWN DOWN DOWN CROSS w25 $rights w1 cap:"${TAG}_${n}_sel" \
    CROSS w1 CROSS w1 CROSS w1 CROSS w2 DOWN CROSS w50 >/dev/null
  for i in 1 2 3; do bash tools/va.sh input submit "$W/tools/vita_input/fight_mix.json" >/dev/null; sleep 15; done
  bash "$PASOS" . cap:"${TAG}_${n}_pelea" >/dev/null
  bash tools/va.sh app close THSV12302 | st >/dev/null
  sleep 5
  bash tools/va.sh fs move --yes "$DATA/recomp-trace.log" "$DATA/pruebas/log_${TAG}_${n}.log" >/dev/null
  bash tools/va.sh fs download "$DATA/pruebas/log_${TAG}_${n}.log" "$W/artifacts/vita-traces/${TAG}_${n}.log" >/dev/null
  echo "$n listo"
done
