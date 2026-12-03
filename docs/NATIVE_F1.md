# Fase 1 del motor nativo: oráculo (en curso)

Escrito el 11 de noviembre de 2026. Objetivo ([ROADMAP_NATIVO.md](ROADMAP_NATIVO.md) §5): la recomp y el motor nativo reproducen el mismo replay, cada uno escribe una traza de estado por fotograma y una herramienta marca el primer fotograma que difiere.

## Hecho

| Pieza | Archivo | Estado |
|---|---|---|
| Lector de `.rep` 12.3 | `native/src/game/replay.c` | lee los 5 replays del usuario sin errores |
| Volcado de replays | `native/tools/repdump.c` | cabecera, mazos, semilla y entradas (`--inputs`) |
| Comparador de trazas | `native/tools/trace_diff.py` (+ `test_trace_diff.py`, 2 pruebas OK) | primer fotograma distinto, campos y contexto |
| Traza desde la recomp | `recomp/host/threads.c` (`state_trace_step`, de la sesión de la recomp) | `T123_STATE_TRACE=<tsv>` en PC; `statetrace.txt` en la Vita. Probada en PC en un combate de historia: 3 466 pasos, HP 10000/5000 y x 480/800 al inicio. `trace_diff.py` la lee y la compara consigo misma sin diferencias. Falta probarla con un `.rep` |
| Traza desde el motor nativo | `native/` | pendiente: necesita la fase 2 (simulación) para tener algo que trazar |

Los replays están en `artifacts/replays/`, fuera de git.

## Primera traza de un replay (PC, 11 nov 2026)

La recomp de PC (`th123_host.exe`) reprodujo `bbb4edb9…` (Meiling vs Yuyuko) entrando por los menús con teclas guionizadas. El guion de `T123_PRESS`, en fotogramas presentados, es este: Z en el 900 para salir del título, 6 veces abajo hasta *Replay*, Z en el 1070 para entrar, Z en el 1150 para *Start Replay* y Z en el 1200 para elegir el archivo. Para que salga en el menú, el `.rep` se copia a `original/replay/`.

- Resultado: `artifacts/oracle/meirin_yuyuko.tsv`, con **10 160 pasos lógicos sin huecos** en la columna `frame`. Al final, el HP de Yuyuko es 0 y el de Meiling 2368. Las capturas de los fotogramas 4000, 7000 y 9500 muestran el combate.
- El replay tiene 8 464 palabras de entrada y la traza 10 160 pasos. La diferencia (1 696 pasos, unos 28 s) puede ser la presentación de cada round, en la que no se lee entrada. No está comprobado.
- **Segunda pasada del mismo replay:** el combate acaba igual (HP 2368 a 0), pero la traza tiene 10 085 líneas en lugar de 10 160, y desde la línea 95 la pose sale un paso adelantada. La traza actual se toma en la espera del hilo al reloj, y esa espera **no coincide 1:1 con los pasos lógicos**. Para que sirva de oráculo hay que muestrearla en la actualización de la batalla. Se lo comuniqué a la sesión de la recomp.
- **Corregido (v2):** la recomp muestrea ahora una vez por update del BattleManager. Engancha la entrada 3 de la vtable del objeto vivo: 0x482530 en replay y 0x480e00 en historia. Dos pasadas del mismo replay dan trazas **idénticas byte a byte**, con 8 592 pasos cada una, y `trace_diff.py` las da por iguales (`artifacts/oracle/v2/`). Hay 8 592 updates contra 8 464 palabras de entrada: 128 pasos de presentación sin entrada. Las trazas anteriores quedan obsoletas.
- **Vita contra PC (mismo replay, consola real):** la traza de la Vita (`artifacts/oracle/v2/meirin_yuyuko_vita.tsv`) tiene 8 574 líneas completas y le faltan las últimas 18 de las 8 592, probablemente porque el archivo no se vació al salir.
  - En esas 8 574 líneas, **todas las columnas enteras (acción, secuencia, pose, HP y espíritu de ambos) son idénticas** a las de PC.
  - Las posiciones y velocidades difieren desde el paso 65, en la quinta cifra: PC da 3.80001 y la Vita 3.8. La diferencia máxima es 0,01 px (paso 6673, p2.y).
  - Esto apunta a la aritmética de punto flotante: el host de PC acumula en x87 y la Vita en `float`; ver [X87_MODE.md](X87_MODE.md). El Windows original, con D3D sin `FPU_PRESERVE`, trabaja en precisión simple, así que **no está medido cuál de las dos coincide con el juego original**.
  - Para el motor nativo, de momento, las posiciones se comparan con tolerancia y el resto de forma exacta.

## Grabación automática de replays de Reimu (PC)

`native/tools/oracle_record.py <guion>` arranca la recomp de PC con teclas guionizadas y hace todo el recorrido: VS Com, Reimu contra Sanae (CPU), el guion de combate (`native/tools/oracle_scripts/*.txt`, con los fotogramas contados desde el inicio del combate), izquierda+Z hasta que acaba, y "Sí" a guardar el replay. Luego mueve el `.rep` a `artifacts/replays/`, lo reproduce desde el menú con la traza activada y lo compara con la traza en vivo. `original/replay/` queda como estaba.

- `reimu_sanae_auto1.rep`: la traza en vivo y la de su reproducción son **idénticas en los 5 536 pasos del combate**. La partida en vivo sigue trazando tras el KO; el replay, no.
- `reimu_basico.rep` (guion `reimu_basico.txt`: caminar, agacharse, tres saltos, 5A×4, 2A, 6A, j.A, B y C): 8 028 entradas. Su reproducción da 8 085 pasos (`artifacts/oracle/reimu_basico.tsv`). La grabación se interrumpió antes de comparar con la traza en vivo.
- Los menús se recorren por número de fotograma presentado, y eso fue estable en todas las ejecuciones. El escenario sale al azar, pero el replay lo guarda.

## Frame data de la wiki (hisouten.koumakan.jp) contra el PAT

La wiki está protegida contra robots (Anubis): con peticiones automáticas da 403 y solo carga desde el navegador. Se comprobó una vez con Reimu. Inicio/activo/total se calculan desde `reimu.pat`: el inicio es la suma de las duraciones de las poses previas a la primera con caja de ataque, más 1.

| Wiki | Inicio/activo/total, daño (wiki) | Acción PAT | PAT |
|---|---|---|---|
| 5A | 8/2/18, 200 | 300 | 8/2/18, 200 |
| 5AA | 7/2/17, 200 | 320 | 7/2/17, 200 |
| 5AAA | 9/5/25, 450 | 321 | 9/5/25, 450 |
| 2A | 9/18/41, 100 | 303 | 9/18/41, 100 |
| 6A | 16/13/43, 750 | 302 | 16/13/43, 750 |

Coinciden las cinco. En la traza de `reimu_basico`, la acción 300 dura 18 pasos al golpear al aire y 27 al conectar, probablemente por el parón del impacto.

Conclusión: la wiki sirve para **traducir nombres de movimiento a números de acción** y como comprobación rápida. Sus datos salen del PAT, que ya leemos directamente. La referencia exacta sigue siendo la traza de la recomp.

## Formato `.rep` (versión 0xd2), deducido de 5 replays

Todo en little endian. Distingo entre lo comprobado (cuadra en los 5 archivos) y lo inferido.

| Desplazamiento | Campo | Confianza |
|---|---|---|
| 0x00 | u16 versión = 0xd2 | comprobado |
| 0x02 | 12 bytes de cabecera. El byte 0x02 vale 1 en los dos replays VS de 0,5 s y 0 en los tres contra la CPU; 0x06–0x07 varían | sin descifrar |
| 0x0e | J1: u8 personaje (índice en el orden reimu…suwako), u8 paleta, u32 n, u16 mazo[n] | comprobado: los personajes coinciden con los nombres de archivo y los mazos con las cartas de cada uno |
| — | 3 bytes (`00 01 00`) | sin descifrar; probablemente el byte final del J1 y el inicio del bloque del J2 |
| — | J2: igual que el J1 | comprobado |
| — | 6 bytes (`01 01 xx 01 yy zz`); `yy zz` son consecutivos (0f 0e, 22 23, 10 11) | inferido: escenario y música |
| — | u32 semilla del generador aleatorio | inferido |
| — | u32 n, u16 entrada[n]; el tamaño del archivo cuadra exactamente | comprobado |

Las entradas usan los bits 0–9; por frecuencia parecen arriba, abajo, izquierda, derecha, A, B, C, D, cambio de carta y declarar carta. Contra la CPU solo hay **una** secuencia de palabras: n = 8227 en un combate de unos 137 s, que encaja con una palabra por fotograma del jugador humano. Esto no está confirmado: puede que el replay guarde pares o que la CPU no se grabe. Lo resolverá la traza de la recomp.

Replays disponibles: Meiling vs Marisa (8227 y 17421 entradas), Meiling vs Yuyuko (8464), y dos VS de 0,5 s sin ninguna tecla pulsada (Reimu vs Sanae, Marisa vs Alice).

## Qué falta para cerrar la fase 1

1. Que la recomp, reproduciendo un `.rep`, escriba por fotograma, en el formato de `trace_diff.py`: `frame`, y por jugador `x y vx vy action seq pose hp spirit` (más cartas y clima después).
2. Confirmar con esa traza qué significa cada palabra de entrada.
3. Un replay de **Reimu** contra la CPU o contra un rival quieto, que es lo que necesita la fase 2.
