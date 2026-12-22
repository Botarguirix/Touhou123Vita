#!/bin/bash
# Captura del editor de mazos de Reimu (perfil 1p) para comparar el texto: título -> Profile
# -> Deck Construction -> profile1p -> Reimu. Solo mira: sale cerrando el juego sin guardar.
#   tools/vita_deck_capture.sh <etiqueta>
set -u
cd "$(dirname "$0")/.."
TAG="$1"
bash tools/va.sh app launch THSV12302 >/dev/null
sleep 75
bash ../_VitaComun/herramientas/vita/vita_pasos.sh . CROSS w4 UP UP UP CROSS w6 CROSS w3 CROSS w6 CROSS w8 cap:"deck_${TAG}" >/dev/null
bash tools/va.sh app close THSV12302 >/dev/null
sleep 5
echo "build/capturas/deck_${TAG}.jpg"
