#!/bin/bash
# Prueba de rendimiento repetible en la Vita (vita-agent, ver _VitaComun/conocimiento/07):
# título -> VS Com -> Reimu contra Sanae -> Hakurei Shrine -> ~2 min de pelea con
# entradas variadas -> cierra el juego (antes de que las entradas lleguen a los menús)
# -> aparta el trace en ux0:data/touhou123vita/pruebas/ y lo descarga.
#   tools/vita_fight_run.sh <etiqueta> [vueltas de 15 s, 5 por defecto: la pelea no debe acabar antes]
# Necesita tools/local.env (VITA_AGENT_SCRIPT) y la consola reservada. Comprobar antes la
# IP con: bash tools/va.sh system snapshot
set -u
cd "$(dirname "$0")/.."
TAG="$1"; LOOPS="${2:-5}"
P=$(pwd -W 2>/dev/null || pwd); d=${P:0:1}; W="/mnt/${d,,}${P:2}"
PASOS="../_VitaComun/herramientas/vita/vita_pasos.sh"
DATA=ux0:data/touhou123vita
st() { grep -o '"status":"[a-z_]*"' | head -1; }
mkdir -p artifacts/vita-traces build/capturas
names() { bash tools/va.sh fs list "$DATA/replay" | grep -o '"name":"[^"]*"' | sed 's/"name":"//; s/"$//'; }
before=$(names)
echo "lanzar: $(bash tools/va.sh app launch THSV12302 | st)"
sleep 45
bash "$PASOS" . CROSS w3 DOWN DOWN CROSS w15 CROSS w1 CROSS w1 CROSS w1 CROSS w2 cap:"${TAG}_stage" DOWN CROSS w100 cap:"${TAG}_fight0" >/dev/null
for i in $(seq 1 "$LOOPS"); do
  bash tools/va.sh input submit "$W/tools/vita_input/fight_mix.json" | st >/dev/null
  sleep 15
done
bash "$PASOS" . cap:"${TAG}_end" >/dev/null
echo "cerrar: $(bash tools/va.sh app close THSV12302 | st)"
sleep 5
# las entradas pueden aceptar "¿guardar replay?": lo nuevo de replay/ se aparta a pruebas/
k=0
while IFS= read -r n; do
  [ -z "$n" ] && continue
  grep -qxF -- "$n" <<<"$before" && continue
  k=$((k + 1)); bash tools/va.sh fs move --yes "$DATA/replay/$n" "$DATA/pruebas/replay_${TAG}_$k" | st
done <<<"$(names)"
bash tools/va.sh fs move --yes "$DATA/recomp-trace.log" "$DATA/pruebas/log_${TAG}.log" | st
bash tools/va.sh fs download "$DATA/pruebas/log_${TAG}.log" "$W/artifacts/vita-traces/${TAG}.log" | grep -o '"bytes":"[0-9]*"'
echo "trace: artifacts/vita-traces/${TAG}.log; capturas: build/capturas/${TAG}_*.jpg"
