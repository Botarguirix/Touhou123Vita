# Checkpoint — 2026-12-23

## Dónde quedamos
- **Beta 0.3.6 publicada** (release `v0.3.6-beta`), sin PR abiertos. Licencia: MIT.
- 2026-12-25: se reescribió el historial (correo noreply, IP y rutas de ejemplo). Los commits anteriores tienen otros identificadores: no mezclar ni subir ramas de clones viejos, volver a clonar. Respaldo local en `artifacts/respaldo-historial/` (contiene los datos viejos, no publicar).
- Incluye: 4 fuentes del sistema en el menú MODS, stick izquierdo como cruceta y la ventana de la IP legible.
- Nada pedido queda pendiente.

## Comprobado en consola (PCH-1010)
- Stick izquierdo (simulado en remoto), las 4 fuentes en la vista previa de MODS y la ventana de la IP con la fuente Original.
- La partida guardada no cambió tras las pruebas.

## Sin comprobar
- Stick movido a mano.
- Negrita, Estrecha y Serif dentro del juego.
- Otros diálogos que usen la ventana de 330x74.
- Pelea completa Vita contra Vita con sync-log y unas 10 conexiones repetidas.

## Ideas abiertas (no empezar sin que el usuario lo pida)
- Juego por internet, ad hoc y cruce con PC.
- De un fork ajeno: agrupar dibujados (sin medir) y pantalla ancha.

## Ojo
- Un primer número de IP de 690 es dato guardado en la partida, no un fallo del port; se corrige bajando los dígitos en esa pantalla.
- La nota `guias/LECCIONES_APORTES_EXTERNOS.md` está solo en la copia local de `_VitaComun`, sin commit. Esa copia tiene además cambios de otra sesión y va atrasada respecto a origin: revisar antes de subir nada.
- Touhou123Vita no tiene ninguna consola reservada.

## Para retomar
- Reglas: `CLAUDE.md` y `AGENTS.md`. Plan: `docs/ROADMAP_RECOMP.md`.
- Compilar: `python recomp/build_vita.py`.
- Vita3K: `docs/VITA3K.md`.
