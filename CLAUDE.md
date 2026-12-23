# Touhou 12.3 → PS Vita

Hablar en español. Seguir `AGENTS.md` (Claude es dueño de `recomp/` y de `docs/ROADMAP_RECOMP.md`).

## Base común (VitaComun)
- Reglas y prompt de arranque: `../_VitaComun/PROMPT_INICIO.md`; conocimiento: `../_VitaComun/conocimiento/00_INDICE.md` (leer solo lo que aplique). Clon del repo VitaComun4Claude; lo nuevo que sirva a todos se propone allí.
- Herramientas de este proyecto: Recompilación estática x86 32 bits → C (`recomp/`), PowerShell 7 + MSYS2 + VitaSDK; reparto de tareas con Codex en `AGENTS.md`. Lista general: `../_VitaComun/HERRAMIENTAS.md`.
- Consolas: reservar con `../_VitaComun/herramientas/vita/vita_reserva.sh` y comprobar con `system snapshot` antes de usarla. IP y datos de consolas solo en `../_VitaComun/LOCAL_ESTE_PC.md` (no se publica).
