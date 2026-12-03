# Roadmap nativo: estado a 12 de noviembre de 2026

Resumen vivo de [ROADMAP_NATIVO.md](ROADMAP_NATIVO.md) (las fases y reglas no cambian). Cada personaje tiene su propio roadmap: [NATIVE_ROADMAP_REIMU.md](NATIVE_ROADMAP_REIMU.md). Los detalles técnicos están en [NATIVE_F0.md](NATIVE_F0.md), [NATIVE_F1.md](NATIVE_F1.md) y [NATIVE_F2.md](NATIVE_F2.md).

Leyenda: ✅ hecho y comprobado · 🟡 hecho en parte o con supuestos · ⬜ sin empezar.

## Fases

| Fase | Estado | Qué hay |
|---|---|---|
| 0. Base | ✅ | `native/` compila para PC (SDL2) y Vita (VPK), render por lotes, atlas con caché de carga, audio, log. 60 FPS en PC y en la Vita en pruebas anteriores |
| 1. Oráculo | ✅ | La recomp escribe trazas por fotograma (con mazo, mano y medidor de carta); herramientas de comparación (`trace_diff.py`, `simcheck.sh`, `oracle_record.py`) y grabación automática de guiones en PC |
| 2. Núcleo de combate (Reimu contra un muñeco) | 🟡 | Movimiento, normales, habilidades, tres hechizos, cartas, daño, proración, pared, empuje: comprobado contra 13 trazas. Faltan guardia, graze, rondas, clima, IA del rival |
| 3. Sistema completo con 2 personajes | ⬜ | Necesita un segundo personaje y un rival que ataque |
| 4. Plantel de 20 personajes | ⬜ | Solo Reimu; Sanae existe como muñeco sin movimientos |
| 5. Modos y menús | ⬜ | La demo arranca directa en Práctica |
| 6. Historia y arcade | ⬜ | |
| 7. Pulido Vita | 🟡 | HUD provisional, escala y cámara corregidas a partir de capturas reales; faltan HUD real, zoom y parallax |
| 8. Red | ⬜ | Fuera del alcance inicial |

## Comprobación contra el original (13 trazas, todas idénticas salvo lo indicado)

`practice_basico`, `practice_check`, `reimu_basico_objs`, `reimu_derribo`, `reimu_dash`, `reimu_umbral5a`, `reimu_d`, `reimu_skills`, `reimu_normales_cards`, `reimu_usocarta`, `reimu_hechizos`, `reimu_236`: idénticas en todos sus pasos.
`reimu_hechizos2`: igual hasta el paso 7488 de 9000. `reimu_cerca`: un único paso distinto en 1692. `reimu_normales`: se queda en el 2358 (se grabó antes de que el host trazara el mazo).

## Hitos para emular el juego casi 1:1

1. **Terminar a Reimu en el núcleo** (ver su roadmap): hechizos restantes, alternativas de habilidades, guardia, graze, rondas y fin de combate.
2. **Rival que ataca**: sin él no se pueden medir guardia, graze, golpes recibidos de un personaje real ni bloqueo. Dos caminos: (a) segundo personaje jugable con movimientos medidos; (b) reproducir las entradas del rival desde la traza (la recomp ya guarda las teclas de ambos) y ejecutar al rival como personaje.
3. **Sistema de combate completo**: guardia y rotura de guardia, graze, clima y arma de cada personaje, cartas de sistema, contrataque, cancelaciones por flags (`cancelable` = 0x20), cartas con costes y mano, fin de ronda y de combate.
4. **Plantel**: cada personaje con su roadmap y su batería de trazas verde (el de Reimu es la plantilla).
5. **Presentación**: HUD real (barras, retratos, reloj, cartas), cámara con zoom por distancia, parallax, efectos, audio por acción.
6. **Modos**: menús, selección, editor de mazos, VS CPU (IA), VS 2P, práctica, replays, perfiles, historia y arcade.
7. **Vita**: 60 FPS estables, carga, memoria, controles.

## Datos externos útiles (revisados)

- SokuLib (`SokuDev/SokuLib`, `src/FrameData.hpp`): nombres de los campos de cada pose y de los flags; ya integrado (ver NATIVE_F2).
- Wiki `hisouten.koumakan.jp`: tablas de daño, arranque y duración, hechizos con coste. Sirve de comprobación cruzada, no da trayectorias.
- `soku.delthas.fr`: portal; remite al Soku Launcher (visor de hitboxes) y a una base de replays.
- Lo que no aparece en ningún sitio (trayectorias exactas de proyectiles, orden de actualización, bloqueos del medidor) sigue saliendo de las trazas de la recomp.
