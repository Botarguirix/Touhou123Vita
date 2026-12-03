# Fase 2 del motor nativo: núcleo de combate (en curso)

Empezada el 12 de noviembre de 2026. Objetivo ([ROADMAP_NATIVO.md](ROADMAP_NATIVO.md)): los replays de Reimu dan en el motor nativo la misma traza que en la recomp.

## Paso 1: alineación del `.rep` con los pasos (hecho para el round 1)

La sesión de la recomp añadió a la traza la columna `pN.keys`: los 8 int32 de personaje+0x754, en el orden horizontal, vertical, A, B, C, D, cambio y carta. Son contadores de fotogramas pulsados; los dos primeros llevan signo.

Con ella y `reimu_basico.rep` (traza `artifacts/oracle/reimu_basico_keys.tsv`):

- **Round 1:** la palabra `i` del `.rep` es la entrada del paso `i + 61`, con **0 diferencias en los pasos 61 a 3117**. Los 61 primeros pasos son la presentación, sin entrada.
- Los bits de la palabra quedan confirmados: 0 = arriba, 1 = abajo, 2 = izquierda, 3 = derecha, 4–9 = A, B, C, D, cambio y carta.
- **Rounds siguientes:** tras el KO del round 1 (hacia el paso 3118), el desfase pasa a 31, con 12 diferencias en los pasos 3273 a 7600; casi al final cambia otra vez. **No está resuelto** cómo graba el `.rep` el final de un round y la presentación del siguiente.

## Paso 2: simulación nativa (empezada)

- `native/src/game/battle.c`: estado del personaje 1, contadores de teclas como los del juego, y animación con las secuencias y duraciones del PAT (`t123_animation`, copiada de `legacy/`).
- Acciones modeladas desde la traza: reposo (0), caminar adelante/atrás (4/5, vx ±4,5) y agacharse (1 → 2 → 3 al soltar).
- `native/tools/sim.c`: `sim <carpeta-dat> <replay.rep> <salida.tsv> [pasos]`. Aplica la alineación del paso 1 y escribe la traza después de cada update, igual que la recomp.

**Resultado medido:** `trace_diff.py` entre `reimu_basico_keys.tsv` (recomp) y `reimu_basico.native.tsv` da **iguales en los 334 primeros pasos, en las 10 columnas del jugador 1** (x, y, vx, vy, acción, secuencia, pose, HP, espíritu y teclas). Ese tramo incluye la presentación, el reposo animado y el comienzo de la caminata.

En el paso ~334 el rival (Sanae, CPU) golpea a Reimu, y desde ahí hacen falta el rival, las colisiones y las reacciones al golpe.

## Paso 3: movimiento y normales de Reimu contra el muñeco de Práctica

**Grabación sin `.rep`:** en Práctica el muñeco (Sanae) no se mueve, y la traza ya trae las entradas de Reimu en cada paso (`p1.keys`). La traza es a la vez la entrada y la referencia. Se graba con `python native/tools/oracle_record.py <guion> --practice`. `native/tools/simcheck.sh <traza>` compila `sim`, lo ejecuta con `--keys` y compara con tolerancia de 0,01 en los flotantes. Esa tolerancia cubre la deriva x87 del host de PC: el vy del salto es 15,00005 en PC y 15 en la Vita.

**Resultado medido** con `practice_basico.tsv` (guion `reimu_basico.txt`, 1 560 pasos): **las 10 columnas del jugador 1 son iguales en los 1 560 pasos.** El jugador 2 coincide hasta el paso 1279. En el 1280 la bala de 5B golpea al muñeco (acción 51, HP 9900), y eso necesita proyectiles e impactos, que aún no están.

Reglas sacadas de la traza, todas en `native/src/game/battle.c`:

| Qué | Regla medida |
|---|---|
| Caminar | acciones 4/5, vx ±4,5 |
| Agacharse | 1 → 2 al acabar la animación; al soltar, 3 → 0 |
| Empuje entre cuerpos | cajas de colisión ±20 → centros a ≥ 39 px. El contacto se detecta con las posiciones previas al paso y se resuelve con las nuevas, repartiendo a medias. Paredes en x 40 y 1240 |
| Salto (6/7/8) | secuencia 0 de preparación (5 pasos); al pasar a la 1, vy = 15 y vx = ±4 en diagonal; gravedad 0,55 por paso; el paso en que y llega a 0 sigue en el aire, el siguiente es la acción 10 (6 pasos) y luego 0 |
| 5A | 300 cerca, 301 lejos: 300 hasta 112,5 px y 301 desde 139,5 px; **el umbral exacto falta por medir** (provisional: 125). 301 avanza: vx 5 en la pose 4 y frena 1,5 por paso desde el segundo paso de la pose 5 |
| 2A (303) | desde de pie o agachada con abajo; al acabar, 2 si sigue abajo y si no 3 |
| 6A (302) | vx 20 en la pose 3 y frena 1,5 por paso; termina con la secuencia 0 (la 1 es la versión cargada) |
| j.A (306) | conserva la física del salto; al tocar el suelo, acción 10 |
| 5B (400) | secuencias 0–3; −200 de espíritu al entrar en la 2 |
| 5C (410) | secuencia 0; −200 de espíritu en la pose 8 |
| Práctica | el espíritu vuelve a 1000 cuando acaba el golpe (ajuste del modo, no del combate normal) |

## Paso 4: impactos cuerpo a cuerpo (`reimu_cerca.tsv`)

Guion `reimu_cerca.txt` en Práctica: acercarse al muñeco y probar la cadena de A, 5A suelto, 2A, 6A, j.A y 5A>5AA. **Resultado medido: ambos jugadores son iguales en los 1 135 primeros pasos**, incluidos el combo 5A>5AA>5AAA, el 2A de 6 golpes y el lanzamiento de 6A hasta que el muñeco llega a la pared.

Reglas medidas:

| Qué | Regla |
|---|---|
| Orden de un paso | entradas de los dos → actualiza P1 → comprueba los golpes de P1 → actualiza P2 → comprueba los de P2 → empuje → paredes |
| Golpe | caja de ataque de la pose actual contra cajas de daño del rival, en el paso en que empieza la pose. Una vez por pose; como máximo N golpes por movimiento (2A: 6, fijado por el código del personaje y no por el PAT) |
| Parón (hitstop) | campo `hit_stop` de la pose. El atacante queda congelado hitstop−1 pasos más; el defensor, si aún no se actualizó en ese paso, hitstop pasos desde el mismo paso. Si hay golpe, el movimiento del atacante en ese paso no se aplica. Las teclas siguen contando durante el parón |
| Daño | daño × tasa del combo, truncado. La tasa baja **de forma aditiva** (1 − proración/1000) por golpe, y 0,01 más en el primero. Comprobado con 2A (100/96/93/90/87/84) y 5A>5AA>5AAA (200/194/427) |
| Reacción | por el campo 18 del bloque de impacto: 1 → acción 50 (vx −15, +3 por paso tras el parón), 2 → 57 (vx −15, +1,5 por paso), 3 → 74 (lanzado: vx/vy de los campos 15/16 en centésimas, gravedad 0,8). Dura lo que su animación |
| Cadena | A pulsada después de conectar (también durante el parón) cancela 5A→5AA→5AAA→5AAAA en el primer paso libre |
| Práctica | la vida del muñeco vuelve a 10 000 cuando se recupera |
| Velocidad | `vx` va relativa a la orientación del personaje (`x += vx × dir`), como la guarda el juego |

Bloque de impacto del PAT: 20 enteros de 16 bits, leídos ahora en `T123Pose.raw40` (`native/src/res/pattern.c`). Usados: 0 daño, 1 proración (‰), 15/16 velocidad de lanzamiento, 18 nivel de reacción. El orden coincide con el `FrameData` de SokuLib; el resto aún no se usa.

**Siguiente diferencia (paso 1135):** el muñeco lanzado llega a la pared y pasa a la acción 78 (rebote). Después hay empuje entre un personaje en el aire y otro en el suelo (las cajas se solapan en vertical), un cambio de orientación y el derribo (97 → 98 → 199 → 3). Conviene grabarlo lejos de la pared antes de modelarlo.

## Paso 5: derribo, dash, giro y esquina

Trazas nuevas de Práctica (guiones en `native/tools/oracle_scripts/`). Estado de la comparación con `simcheck.sh`:

| Traza | Pasos | Resultado |
|---|---|---|
| `reimu_dash` (dash, frenada, dash atrás, barrido de 5A) | 1 385 | **iguales, 20 columnas** |
| `reimu_umbral5a` (5A y f.5A con el muñeco retrocediendo hasta la pared) | 1 993 | **iguales, 20 columnas** |
| `reimu_derribo` (cruce por encima, 6A, derribo completo) | 663 de ~960 | igual hasta la bala de 5B |
| `practice_basico` / `practice_check` | 1 280 / 1 197 | igual hasta la bala de 5B; Reimu sola, entera |
| `reimu_cerca` | 1 135 | igual hasta el rebote en la pared |

Reglas nuevas:

| Qué | Regla medida |
|---|---|
| Golpe y movimiento | el golpe se comprueba con la posición de antes de moverse en ese paso; si conecta, el movimiento no se aplica (umbral5a 834: a 846 px f.5A no alcanza, a 851 sí) |
| Empuje | con cajas 2D: contacto si se solapan en altura y al menos 1 px en x, con las posiciones previas; también en el aire (derribo 217-225) |
| Giro | de pie, caminando o agachado, mira al rival (derribo, tras cruzar por encima) |
| Fin de golpe | el estado neutro sale de la entrada en el mismo paso: si adelante está pulsado, ya camina (dash 1035) |
| Dash (200) | doble toque (8 pasos entre toques; el máximo de la ventana falta por medir, usado 15). 6 pasos quieto; en la pose 3, vx 15,5 y −0,5 por paso hasta 8 mientras se mantenga; tras 9 pasos en marcha, al soltar pasa a 204, que frena 0,75 por paso. Coincide con la wiki: inicio 7F, compromiso 8F |
| Dash atrás (201) | 6 pasos quieto; salto bajo vx −14, vy 4, gravedad 0,5; al tocar el suelo frena +3 por paso |
| Lanzado (74) | gravedad 0,8; al bajar vy de 2 pasa a la secuencia 2 sin gravedad ese paso; el paso en que llega al suelo sigue en 74 |
| Derribo | 97: 6 pasos en el suelo, rebote vx −10, vy 7,5, gravedad 2; al caer, 15 pasos más; luego 98 (10), 199 (26) y 3 (levantarse; en Práctica, vida al máximo) |
| Esquina | si el que recibe ya está contra la pared y el retroceso lo empuja hacia ella, el atacante retrocede 0,75 × esa velocidad (umbral5a 1098-1101) |
| 5A cerca/lejos | sigue entre 112,5 y 147 px (provisional 125): al golpear, el muñeco retrocede 34,5 px por intento y no se pudo afinar más |

## Paso 6: proyectiles (columna `pN.objs`)

La sesión de la recomp añadió los objetos vivos de cada personaje: lista `std::list` en [personaje+0x6F8]+0x5C, con acción:secuencia:pose:x:y:vx:vy. Traza: `reimu_basico_objs.tsv`. El simulador escribe los suyos en `pN.objs_nativo`, columna que `trace_diff` no compara porque no lleva secuencia ni pose; sirve para depurar.

| Objeto | Regla medida |
|---|---|
| 5B (800) | 5 balas, una al empezar cada pose de la secuencia 2 de 400, a +10, +5, 0, −5 y −10°. Nacen en (x + 114, 96) con velocidad 15,2, aceleran +0,2 por paso en línea recta y ya avanzan en el paso en que nacen. Caja ±13, daño 100, proración 97 %. Reacción 51: vx −20, +3 por paso |
| 5C (801) | nace en la pose 8 de 410 en (x + 48, 100) a 10 + 0,35 por paso. Tras golpear avanza un paso más a toda velocidad y luego sigue a 2,35, golpeando cada 6 pasos hasta 3 veces. Caja ±43, daño 275, proración 95 %. Reacción 58: vx −20, +1,5 por paso. **El seguimiento al rival no está modelado**: en las trazas el rival está a la misma altura |
| Orden | los objetos de un jugador se mueven y golpean justo después de él, antes de que el rival se actualice |
| Parón | el atacante no se congela; el defensor usa el campo 8 del bloque (parón del defensor; el campo 7 es el del atacante, 0 en las balas). Las balas golpean también durante el parón del defensor |
| Esquina | el retroceso del atacante contra la pared solo se aplica a golpes cuerpo a cuerpo, no a balas |

Resultado: todas las trazas de Práctica coinciden **hasta el segundo golpe de 5C**: practice_basico 1 404, practice_check 1 321, reimu_basico_objs 1 360, reimu_derribo 881. reimu_dash (1 385) y reimu_umbral5a (1 993) siguen iguales enteras. Las posiciones de las balas coinciden con las del juego hasta el último decimal impreso.

**Daño (resuelto después):** leyendo la función de multiplicador de daño del original (0x463f50, en el C generado de la recomp), la tasa del combo **se multiplica** por la proración y hay un factor de vida: `0,7 + 0,3 × vida/vida máxima` cuando la vida no está llena. Con truncado cuadra en todos los golpes medidos (2A, la cadena de A, 5B y 5C). Con eso, **practice_basico (1 560), practice_check (1 400), reimu_basico_objs (1 439), reimu_derribo (935), reimu_dash (1 385) y reimu_umbral5a (1 993) son iguales enteras**, las 20 columnas. Solo `reimu_cerca` sigue parando en el rebote en la pared (1 135). No están modelados los modificadores de clima, cartas ni los bits de +0x4ad (×0,8 / 0,85 / 0,925), que en estas trazas no aparecen.

**VPK de prueba (`T123Native-F2-prueba.vpk`):** la simulación corre en la Vita con Reimu controlada contra el muñeco (Sanae). Las poses salen del PAT: 138 imágenes de Reimu y 58 de Sanae en atlas RGBA4444. Sin probar todavía en la consola.

## Paso 7: todos los normales de Reimu (`reimu_normales.tsv`)

Guion `reimu_normales.txt`. Teclas del host de PC: A = D, S = cambiar carta, D = usar carta (acción 540). **Resultado medido: iguales los 2 268 primeros pasos, ambos jugadores y las 20 columnas.** La primera diferencia es el contador de la tecla de cambio de carta (sistema de cartas, aún sin hacer). El resto de trazas siguen iguales enteras.

| Movimiento | Regla medida |
|---|---|
| 3A (304) | abajo+adelante+A. Secuencia 1: salto vx 10, vy 12, gravedad 0,75. Al aterrizar pasa a la secuencia 2 deslizando (−1,5 por paso); el paso de aterrizaje ya cuenta como fotograma de la pose |
| 66A (305) | A durante el dash; conserva la vx del dash −0,5; vx 10 en la pose 3; −1 por paso desde el 2.º paso de la pose 5 |
| 2B (402) | onda por el suelo (807) en x + 114 a 20, sin avanzar al nacer; tras golpear, 1,5. La secuencia 2 dura 12 pasos y el golpe acaba con la 3 |
| 6B (401) | 5 amuletos a 45, 40, 35, 30 y 25° desde (x + 90, 158) |
| 2C (412) | pilar: 10 segmentos (808) cada 5 pasos, 105 px más alto cada uno, subiendo 5 px por paso; viven 27 pasos y golpean una vez. Siguen saliendo aunque el golpe haya terminado. La secuencia 1 dura 21 pasos |
| 6C | Reimu no tiene: sale 5C |
| j2A (308) | conserva la física del salto; la secuencia 1 (en bucle) acaba al bajar de 100 px |
| j6A (307) | 10 pasos quieta en el aire; luego vx 15, vy 5, gravedad 0,35 y −0,5 por paso hasta 6 |
| j8A (309) | en la pose 2, vx 5, vy 15, gravedad 0,9 |
| j5B / j5C (404/414) | al entrar, vy = (vy − g) × 0,2 o × 0,25 y flota con vy constante. j5B: 5 amuletos cada 3 pasos a −25…−45° desde (x + 83, y + 115) y la secuencia 2 dura 21 pasos. j5C: amuleto teledirigido desde (x + 62, y + 108) a −10° |
| Caída (9) | al acabar un ataque aéreo; hereda la gravedad del movimiento |
| Teledirigido (801) | gira 0,5° por paso hacia el rival (altura + 100; la altura de apuntado es una aproximación) |
| Reacciones nuevas | nivel 3 con campo 13 = 71 → 52 (golpe fuerte en el suelo, vx −25, +3 por paso). Lanzamientos: la acción va en el campo 13 (74, 77, 72) y la velocidad en los campos 15/16; 72 tiene gravedad 1,3. Golpe sin parón: el primer update del defensor no aplica gravedad |
| Rebote en el suelo | vx = mitad del lanzamiento, vy = ceil(\|vy al caer\|) / 2 (el original redondea hacia +∞) |
| Empuje | dos pasadas: antes de moverse (si ya estaban en contacto) y después; contra la pared el que está pegado no se mueve |
| Daño | bits del defensor (+0x4ad): tras un golpe de 2C (flags de ataque 0x00020000) los siguientes valen ×0,8. El bit exacto del original (frameData+0x49) falta por confirmar |

## Paso 8: movimiento con D (`reimu_d.tsv`) — iguales los 1 799 pasos

| Qué | Regla medida |
|---|---|
| D en el suelo | 6D / 4D = dash / dash atrás; D sola, nada |
| Salto alto | 8D → 208: vy 20, gravedad 0,65. 9D / 7D → 209: vx ±8, vy 17,5, gravedad 0,65. 5 pasos de preparación, como el salto normal; la vx solo aparece al despegar |
| Caída en saltos | limitada a vy −20 (en las caídas de ataques aéreos no hay límite) |
| Vuelo (D en el aire, 214) | 6 pasos quieta; luego 10 px/paso en la dirección pulsada al pulsar D (adelante si no hay ninguna). Dura mientras se mantenga D, 16 pasos como mínimo; después frena 9 pasos (vy −0,6 por paso) y cae (9) con gravedad 0,6. Hacia atrás usa las secuencias 3-4 y frena con la 6. Espíritu: −10 por paso de vuelo (incluido el que empieza a frenar) y +6 por paso al frenar |

## Paso 9: habilidades (en curso, `reimu_skills.tsv`)

- **Reconocimiento de mandos:** `native/src/game/input.c` es copia de `legacy/src/input.c`: búfer de 90 muestras y comparador de patrones de 0x46cc90, ya contrastado contra el x86. Cada paso se añade la muestra del productor 0x46d5d0: ejes por signo y botones solo en el paso en que se pulsan. Al pulsar B o C en el suelo se prueban 623X, 421X, 214X y 236X con 15 pasos de historial; el comodín X da 2 para B y 3 para C, que se suman a la acción base. Con esto 214B se dispara en el mismo paso que en el original.
- **Lo que parecía incoherente era el guion:** las dos primeras habilidades caían en la presentación del round y se perdían, y eso desplazaba todo un movimiento. Mapeo confirmado: 214B/C → 520/521, 623B/C → 560/561, 421B → 540; en el aire, j214B/C → 522/523 y j236B/C → 502/503. La 236 en el suelo hay que regrabarla.
- **Agachada → caminar:** al soltar abajo con una dirección pulsada camina directamente, sin la acción 3.
- **214B/C (520/521):** estático. La secuencia 1 es la de mantener el botón; sin mantenerlo dura 1 paso. −200 de espíritu a los 24 pasos, cuando sale la esfera 815 desde (x + 126, 96) a 12 (B) o 25 (C) px/paso. **Pendiente:** la esfera viaja hasta x ≈ 760 y estalla en 4 objetos (815:1/2) que son los que golpean (300 y luego 221), y eso aún no está modelado.
- **623B/C (560/561):** 12 pasos en el suelo; en la secuencia 1, −200 de espíritu y salto con vx 4,5, vy 14 (B) o 22,5 (C) y gravedad 0,75; la 2 cae en bucle y al tocar el suelo pasa a la 3 (17 pasos). 623B es igual al original de principio a fin.
- **421B (540):** 22 pasos en el suelo y luego reaparece 208 px arriba (en el aire, desplazada hacia el rival), sube con vx 6, vy 8 y gravedad 0,7, y cae en picado (vx 7,5, vy −24) creando el objeto 820. Pendiente.
- **Esfera de 214 (815), modelada:** no se mueve en el paso en que nace; avanza 14 pasos a 12 (B) o 25 (C) y se para; 5 pasos después estalla (secuencia 3, caja ±35×115, 300 de daño, lanzamiento 74 a 24,5/12,5) y golpea al estallar y 6 pasos después; desaparece a los 34 pasos. Los 4 satélites son decorativos. El 2.º golpe (221) confirma la regla de ×0,8 por el bit 0x20000 del golpe anterior. Con esto, reimu_skills es igual 328 pasos; ahí el muñeco choca con la pared (rebote 78, pendiente).
- **Rebote en la pared (78), modelado:** el paso en que el lanzado toca la pared sigue en 74; el siguiente pasa a 78, quieto 3 pasos; en la secuencia 1 se da la vuelta y sale con vx −5, vy 3 y gravedad 0,5 hasta tocar el suelo (luego 97). El rebote en el suelo usa la mitad de la **vx al caer**, no la del lanzamiento. Empuje: si uno ya estaba contra la pared antes del paso, después del límite de la pared hay otra pasada y el otro sale del todo; si llega a la pared en ese mismo paso, no hay pasada extra. Con esto **reimu_skills es igual 1 077 pasos** (214B/C y 623B/C enteros; se para en 421) y **reimu_cerca 1 141**. Queda un caso: el paso en que el muñeco se separa de la pared con Reimu empujando (cerca 1141), en el que el original no empuja.
- **Todas las habilidades de `reimu_skills` (2 986 pasos) iguales, los dos jugadores:**
  - **421B/C (540/541):** 27 pasos quieta (también en el aire, sin gravedad; en el aire no aplica la regla ×0,25). En la secuencia 2 reaparece en x = rival − 180·dir, y = 200, con vx 6, vy 8 y gravedad 0,7; en la pose 7 cae en picado (7,5, −24) sin gravedad; al aterrizar, secuencia 4 (20 pasos).
  - **Aire (502/503, 522/523):** al entrar, vy = (vy − g) × 0,25 y flotan con vy constante hasta la secuencia 4 (gravedad 0,6); al acabar, caída (9). j214 suelta la esfera 815 a los 23 pasos desde (x − 55, y + 107). En j236, B salta de la secuencia 0 a la 2 y C pasa 8 pasos por la 1; la 3 dura 11 pasos. Reimu no tiene 623 en el aire: sale j5C.
  - **Reacciones:** con nivel 3, el campo 14 decide. A 0, golpe fuerte en el suelo (52); distinto de 0, lanzamiento con la reacción del campo 13 (623C: 71, con vx 6,5 y vy 18,5). La gravedad va por reacción: 72 → 1,3; 71 → 1 al subir y 0,5 desde vy ≤ 0,5 (y cambia de secuencia en la cima, como 74 y 72); 74/77 → 0,8. Un lanzamiento hacia abajo (73) en el suelo cae al primer paso libre.
  - **Rebote en el suelo:** vx = trunc(\|vx al caer\|) / 2 (6,5 → 3).
- **236B/C en el suelo (500/501, `reimu_236.tsv`, igual 859 pasos):** misma estructura que j236 sin flotar. Dos amuletos 810 a ±20° desde (x + 114, 96) a 15 px/paso, a los 19 (B) o 27 (C) pasos. Por edad: 1-10 vuelan; 11-34 frenan 1,5 por paso hasta 0; desde 35 persiguen al rival (altura + 100) girando 2° por paso y acelerando 0,75. Las poses alternan cada 5 pasos y **los datos de impacto son los de la pose actual**: con el bit 0 de los flags de ataque la reacción es 58; sin él, 52. Tras golpear: en la secuencia 1, un paso más frenando y luego 0,5; en la 2, un paso normal, 6 pasos a 2,75 y vuelve a acelerar; golpean otra vez a los 6 pasos y se quedan quietos. **Pendiente:** el 2.º golpe del amuleto alto llega un paso antes que en el original (cajas de daño del muñeco en la reacción 58).
- **Daño, dos correcciones:** el factor de vida usa la vida del **principio del paso** (dos amuletos en el mismo paso hacen 200 + 190), y la tasa se guarda en float **redondeando hacia +∞** como el x87 del original (0,95 → 0,95000005; sin eso, 189 en vez de 190).
- **Resultado anterior:** reimu_skills era igual 294 pasos, los dos jugadores; Reimu sola, hasta el 862. Lo siguiente es la esfera de 214, porque sin ella el muñeco no sale despedido y lo que viene después diverge. El resto de trazas sigue igual.

## Habilidades (primer intento, superado por el paso 9)

Las habilidades van con B o C; A con un movimiento de mando sale el normal. En una primera grabación, 236B → 500, 214B → 520, 623B → 560 y 421B → 540 (la 4.ª habilidad de Reimu es 421, no 22), y j214B → 502. En una segunda grabación con el mismo guion, los números no casan con la primera. **El reconocimiento de mandos (búfer de entradas y ventanas entre direcciones) hay que estudiarlo en el original antes de modelarlo**; su búfer está en personaje+0x7b0 (ver [INPUT_STATE.md](INPUT_STATE.md)).

**Nota previa (superada):** el 2.º golpe de 5C hace 259 en el juego y 258 aquí (275 × 0,94 = 258,5); el 3.º hace 244 (275 × 0,89 = 244,75, truncado). Redondear arregla el 2.º pero rompe 5AAA (427) y el 3.º de 5C, así que la fórmula de daño no es exactamente "truncar base × tasa aditiva". Hacen falta más golpes de varios impactos, o leer la función de daño del original.

**Pendiente:**
- **Rebote en la pared** (78): con un lanzado contra la pared hay un empuje que no está entendido. Probé a resolver el solape tras la pared y empeora un paso, así que se descartó.

## Siguiente

1. Grabar replays con un **rival quieto**, para aislar el movimiento de Reimu: modo Práctica si guarda replay, o el VS 2P con el jugador 2 sin pulsar nada.
2. Ampliar el modelo: caminar hacia atrás, saltos (gravedad y velocidad salen de la traza), dash y normales (5A = acción 300 y el resto, según la tabla de NATIVE_F1.md).
3. Resolver la alineación del round 2.

## Caché de carga (escenario y personajes)

Arrancar en la Vita costaba unos 9 s: 2,7 s leyendo los tiles del escenario, 1,1 s codificándolo en DXT5 y unos 6 s descifrando y empaquetando las poses de los personajes. Ahora, la primera vez se guardan los atlas ya en formato de GPU (y la tabla de imágenes) en `ux0:data/touhou123vita/cache/` (en PC, `cache/` dentro de la carpeta de datos), y los arranques siguientes los leen directamente. La clave incluye el nombre, la lista de acciones y el número de imágenes del PAT; si no cuadra, se regenera. Son datos derivados de los DAT del usuario: nunca van en el VPK ni en git.

Medido en PC: personajes de 117 ms a 24 ms; el escenario, sin decodificar ni codificar. En la Vita aún no está medido.

**Build de la Vita:** con el código nuevo, `vita-elf-create` se colgaba al procesar las reubicaciones de `_vfiprintf_r` (libc), un fallo parecido al que tuvo la recomp con `fscanf`. Ni `-O0` ni sustituir `__assert_func` lo evitaba. Se arregla enlazando con `-ffunction-sections -fdata-sections -Wl,--gc-sections` (`native/build.py`), que además deja el VPK en 561 KiB. Se mantiene un `__assert_func` propio en `plat_vita.c` que escribe al log y sale.

## Paso 10: cartas (empezado)

La sesión de la recomp añadió `pN.cards` a la traza: `g=<medidor>;h=<mano>;d=<mazo restante>`. Medidor en +0x5E4, mazo (tamaño de la deque `queue` de DeckInfo) en +0x5C0, mano en la deque de +0x5EC. Traza: `reimu_normales_cards.tsv`.

**Medidor (modelado; igual al original hasta el paso 1959):**
- Al golpear suma el campo 11 del bloque de impacto: onda de 2B 80, pilar y 5C 20.
- Al disparar suma una cantidad fija por movimiento: +10 por amuleto de 5B/6B/j5B, +30 la onda de 2B, +50 por 2C, 5C/j5C y la esfera de 214, +25 por cada amuleto de 236.
- A 500 se roba una carta, el medidor vuelve a 0 (el exceso se pierde) y el mazo baja en 1. Máximo 5 cartas en la mano.

**Pendiente:**
1. **Qué carta se roba.** El mazo se baraja al empezar copiando `DeckInfo.original` en `queue` en orden aleatorio. Hay que localizar esa rutina y su generador (SokuLib: `rand(n)` en 0x4099F0 y el MT en 0x4098D0; `legacy/` ya portó un MT19937 con semilla 5489). Sin eso, el motor sabe cuándo roba, pero no qué.
2. **Usar carta (tecla de carta, keys[7]).** Con la carta 100 en la mano (la de habilidad de 236) sale la acción 500. Depende de saber qué carta es.
3. **Tecla de cambiar carta:** en el paso en que se pulsa, la traza da 4 en vez de 1 y luego sigue 2, 3, 4, también con 0 o 1 cartas en la mano.
4. Cartas de sistema y de hechizo.

## Barajado del mazo (resuelto)

Medido con la traza `# deck` de la recomp (orden completo del mazo en el paso 0 y en cada robo) sobre `artifacts/replays/deck_vs.rep`:

- Al empezar el combate se siembra el MT19937 estándar (0x409890) con la semilla del `.rep` (0x678d55f2 en ese replay). Antes del paso 0 se consumen 209 números.
- Se baraja primero P1 y luego P2 (0x435d80 → 0x435c70): 100 veces `i = rand(20)` con `rand(n) = genrand / (0xFFFFFFFF / n)` (0x4099f0). Se saca el elemento `i` y se **mete por delante** (no por detrás). Se parte del orden del mazo en el `.rep`.
- Se roba por delante.
- Resultado: los dos mazos del paso 0 coinciden 20/20 (`native/src/game/rng.c`, `battle_set_decks`). Los robos posteriores de P2 no se pueden comparar todavía porque el simulador no reproduce al rival de VS Com.
- Si en el mazo hay 5 copias o más de una carta, 0x435d80 llama antes a 0x433a50 (sin estudiar).
- En Práctica no se conoce la semilla (en el paso 0, mt=205).
- El segundo round vuelve a barajar (paso 5333 de deck_vs): está pendiente de comprobar con qué semilla.

## Medidor y uso de cartas

- **Medidor del que recibe:** gana `daño / 20`, truncado. Cuadran 10 de 10 golpes de `reimu_normales_cards` (600 → 30, 151 → 7, 275 → 13).
- **Tecla de cambio:** en el paso en que se pulsa, el contador del original vale 4; después sigue 2, 3, 4... Visto en 4 trazas. El motor solo lo reproduce al trazar. `reimu_normales` pasa de 2268 a 2358 pasos iguales.
- **Columna `p.cards`:** el motor la escribe como la recomp (`g=medidor;h=mano;d=mazo`), así que trace_diff ya la compara. En Práctica la semilla no se conoce y `sim --keys` toma el orden inicial del mazo de las líneas `# deck` de la traza.
- **Carta de habilidad (100–103):** se gasta al pulsar y sale como su habilidad B. 100 → 500 está medido; 101 → 520, 102 → 540 y 103 → 560 son supuestos.
- **Cartas de hechizo** (`reimu_usocarta`): todavía no están implementadas.
  - 208 lanza la acción 608 y se gasta 12 pasos después de pulsar.
  - 200 lanza la acción 600 y a los 4 pasos se gastan dos cartas: la 200 y la siguiente de la mano. Su coste es 2.
  - Falta la tabla de costes y el movimiento de cada hechizo.
- **Levantarse (acción 3) con abajo pulsado:** vuelve a agacharse (1) en ese mismo paso (`reimu_usocarta` 329).
- **reimu_usocarta:** es igual hasta el paso 1779, el primer hechizo.

### Hechizos: coste y declaración (implementado)

- **Costes:** salen de `data/csv/reimu/spellcard.cv1`, que se descifra con un XOR cuya clave empieza en 0x8b, suma 0x71 y la suma crece 0x95 en cada byte. La 4.ª columna es el coste de los hechizos (200: 2, 201: 5, 204: 2, 206: 4, 207: 3, 208: 1, 209: 2, 210: 4, 214: 3, 219: 5). En las cartas de habilidad es la ranura (100 → 236, 101 → 214, 102 → 623, 103 → 421). Coincide con lo medido: 208 gasta 1 carta y 200 gasta 2.
- **Uso:** la carta de la mano lanza la acción 600 + (id − 200) si hay tantas cartas como su coste.
- **Gasto:** las cartas se gastan al entrar en la pose con flags 0x7000 (608 p4, 600 p2).
- **Parón del rival:** en ese momento el rival se congela lo que dura la pose (40 pasos en 608).
- **reimu_usocarta:** es igual hasta el paso 1831. Ahí empieza el movimiento propio del hechizo 608, que falta por modelar, igual que el de cada hechizo.

### Hechizos 208 (608) y 200 (600), parón de tiempo y robo

- **Parón de tiempo:** dura 40 pasos desde que se gastan las cartas. El rival no se actualiza y su parón por impacto no avanza. Los objetos del que declara se paran desde el paso siguiente. En el 600, los 10 pasos de impacto del muñeco quedan repartidos: 4 antes del parón y 6 después.
- **Robo:** el medidor se queda en 500 y la carta se roba al final del paso del personaje, solo si no estaba congelado (el muñeco llega a 500 en el paso 1919 y roba en el 1969).
- **608, movimiento:** en la pose 5 salta con vx −2 y vy 7,5, con gravedad 0,3. La secuencia 1 dura 22 pasos. Al tocar el suelo pasa a la secuencia 3.
- **608, esferas 858:** salen 3, cada 6 pasos desde la pose 10, en (x + 80, y + 120).
  - Velocidad 15 a 10°, 20° y 30° de la vertical; gravedad 0,5 antes de moverse.
  - Bajo el suelo rebotan (vy × −0,7).
  - Golpean una vez entre rebotes y dos como máximo.
  - Daño 500 con lanzamiento 71: los niveles 13 y 14 con el campo 14 distinto de 0 lanzan.
- **600:** de momento solo está la secuencia 1, de 32 pasos. Faltan sus proyectiles 850, que persiguen al rival; `reimu_usocarta` coincide hasta el paso 2088.
- **Cambio de carta (L en la demo):** la primera de la mano pasa al final. El orden exacto no está medido.

### Hechizo 200 (600): proyectiles 850 (hito: reimu_usocarta completa)

- **Salida:** 5 pares, uno cada 5 pasos desde que empieza la secuencia 1 del 600. Nacen en un anillo de radio 35 alrededor de (x + 18, y + 120), con el par simétrico respecto a esa altura. Pares (secuencia, ángulo): (3, 225°), (4, 195°), (5, 195°), (3, 225°), (4, 255°). Velocidad inicial 15.
- **Movimiento** (medido ajustando contra la traza, error de décimas de píxel):
  - frenan 0,6 por paso hasta pararse (25 pasos), uno más parados y entonces aceleran sumando 1,5 × el vector unitario hacia el rival (x, y + 100) a la velocidad;
  - desaparecen a los 66 pasos de salir.
- **Esferas 858 del 208:** tras rebotar en el suelo, al llegar al vértice (vy < 0,5) se quedan quietas 5 pasos (secuencia 1) y desaparecen.
- **Pendiente:** golpes de los 850. En la traza el muñeco está tumbado y no los recibe.
- **Comprobación:** `reimu_usocarta` es idéntica en sus 2241 pasos (22 columnas, medidor y mano incluidos).

### Tanda reimu_hechizos (6326 pasos, 22 columnas idénticas) y cierre de reimu_236

Grabación nueva con la mano llena y varios usos de carta (`native/tools/oracle_scripts/reimu_hechizos.txt`). Hallazgos:

- **Habilidades con carta:** el daño sube ×1,1 (236 por carta: 429 en lugar de 390). El bono lo heredan los proyectiles al nacer.
- **Carta de sistema 1:** acción 694, 61 pasos (la secuencia 1 en bucle dura 21). Gasta la carta al pulsar. Con ella el espíritu sube +10 por paso en lugar del relleno instantáneo de Práctica; el efecto dura entre 245 y 525 pasos (300 es un supuesto). Al acabar con abajo pulsado pasa directo a agacharse.
- **Hechizo 200, golpes:** cada proyectil 850 golpea una vez con 350 de daño, parón 10 y lanzamiento 71 (vx 4, vy 16), se queda quieto 22 pasos y desaparece. Dos proyectiles pueden golpear en pasos seguidos pero el segundo del mismo paso no cuenta: los proyectiles comprueban con la postura del defensor de antes de los golpes del paso (`pre_pose`). Con ello cuadra la proración (350, 263, 483...).
- **Bloqueo del medidor:** tras gastar un hechizo, el medidor del que lo lanzó no sube entre 221 y 471 pasos (300 es un supuesto). El del rival sigue subiendo.
- **Onda de 2B (807):** sin golpear, a los 10 pasos pasa de 20 a 1,5 px por paso y desaparece a los 26.
- **Amuletos 810 en el aire (j236B/C):** salen a (x + 50, y + 108), a ±20°, velocidad 15, el de abajo primero. Con esto y las dos correcciones siguientes `reimu_236` coincide entera (1550 pasos; antes fallaba en el 859):
  - los proyectiles necesitan 1 px de penetración para golpear (un solape de 0,75 px no cuenta; los golpes cuerpo a cuerpo siguen con `<`);
  - el empuje contra la pared al atacante solo se da en golpes cuerpo a cuerpo, no en los de proyectiles.
- **reimu_cerca:** un único paso (1141) difiere en todo el combate (1692 pasos); el resto coincide. Se deja como está.

### Tanda reimu_hechizos2 (primera parte igual hasta el paso 4153 de 9000)

Segunda grabación larga (`reimu_hechizos2.txt`, mazo distinto). Salió, por primera vez, el hechizo de coste 5 (acción 601, paso 7361; mano vacía y 3174 de daño al muñeco) y más casos de cartas. Medido e implementado:

- **Carta 102 → habilidad 540 (421), 103 → 560 (623):** la 102 sale como 540 (corrige el orden supuesto por la lista).
- **Se puede usar carta** también en la acción 3 (levantarse) y cancelando 5A/2A/2B/6B/2C (ejemplo: la carta 1 en plena recuperación de 2B, paso 3401).
- **421 con carta:** la pose 5 de la secuencia 2 dura 4 pasos en lugar de 7 (sin explicar) y suma +50 al medidor al empezar el picado.
- **Carta de sistema 1:** el efecto sube el espíritu +10 por paso solo a partir de que acabe la secuencia 0 de la animación (21 pasos); dura entre 335 y 465 pasos (400 es un supuesto).
- **Contador de la tecla de carta:** no cuenta mientras otro botón de ataque ya estaba pulsado el paso anterior (se queda congelado).
- **Despertar del rival (199):** el descuento del combo se reinicia al empezar el despertar, no al acabar (el relleno de vida de Práctica sí es al acabar). En el último paso del despertar el original aún golpea a los proyectiles 850 como si estuviera ya de pie (acción 3).
- **Pendiente:** con el rival lanzado, el seguimiento de los 850 se desvía unos 2 px y el golpe siguiente llega un paso tarde (4154). El objetivo no es simplemente (x, y + 100) del rival cuando este se mueve: hace falta más estudio. Moverlos tras actualizar a los dos personajes se probó y rompe el golpe del 4129.
- **Pendiente:** hechizo 201 (acción 601, coste 5), de 7361 a 7506.

### Avance de reimu_hechizos2 (igual hasta el paso 7431 de 9000)

- **Seguimiento de los proyectiles 850:** giran como mucho 0,5° por paso hacia el rival y aceleran 1,5 (error de ~0,1 px con el rival lanzado; parado, apuntan directo). Antes se desviaban 2 px.
- **Bloqueo del medidor tras un hechizo:** entre 221 y 230 pasos desde que se gastan las cartas (se usa 225).
- **Carta guardada:** la pulsación de la tecla de carta se guarda 8 pasos y se usa en cuanto se puede. Durante 2B/6B/2C solo cancela una vez pasada la preparación y justo después de soltar la onda (4391 → 4396).
- **Golpes de amuleto 810 contra un rival que ya vuela:** lo lanzan con la reacción 71 (vx −8, vy 8) en lugar de la 58/52, y hacen un 20 % menos de daño (sin explicar). No se aplica a los 850 ni a las esferas 858.
- **Pared:** solo la reacción 74 rebota (78). Las demás (71, 72) se quedan pegadas y pierden 1 de vx por paso.
- **Parón de tiempo:** si el rival está quieto y justo cambia de pose en el paso en que empieza el parón, ese cambio ocurre y el parón dura 40 pasos más (hechizos2 7369).
- **Pendiente:** el hechizo 201 (acción 601, coste 5): tres tipos de proyectil (853 en cinco curvas, 890 anclas y 891 explosiones) y el espíritu del que lanza sube 6 por paso mientras dura. Es el siguiente bloque grande.

### Escala y cámara (capturas de la recomp con `T123_CAPTURE`)

Comparando capturas reales (Práctica, Reimu contra Sanae, torre del reloj = `bg12`) con la demo nativa:
- **Sprites al doble:** las imágenes de pose se dibujan a ×2 y el ancla (`ox`, `oy`) está en unidades de pantalla (la pose 0 de Reimu mide 128×128 y su ancla vale (90, 234)). La demo los dibujaba a ×1 y los personajes salían a la mitad de tamaño frente al escenario.
- **Mundo a 1:1:** 320 unidades entre los personajes son ~335 px en pantalla; la cámara sigue al punto medio, como antes.
- **Escenario:** el de las capturas es `bg12` (1400×1200, 25 de 30 tiles). El suelo queda con los pies en y = 415 de 480 y la cámara enseña unos 145 px más de cielo que antes.
- Pendiente: zoom/seguimiento vertical de la cámara según la distancia entre personajes, parallax del fondo y el HUD real (relojes, barras, retratos).

### Nombres de los campos de pose (SokuLib) y qué cubre cada dato

La comunidad documenta la estructura de cada pose del juego en `SokuDev/SokuLib` (`src/FrameData.hpp`, clases `CharacterFrameData`). Los campos coinciden con los que se midieron aquí sobre el bloque `raw40` y los flags:

- **Bloque de impacto** (índice de `raw40` → nombre): 0 daño, 1 proporción (proración), 2 daño de guardia, 3 daño de espíritu, 4 untech, 5 power, 6 límite, 7 parón del atacante al golpear, 8 parón del defensor al golpear, 9 y 10 lo mismo al ser bloqueado, 11 carta al golpear, 12 carta al ser bloqueado, **13 reacción si el rival está en el aire**, **14 reacción si está en el suelo**, 15 y 16 velocidad de salida (×100). Con esto se explica el comportamiento medido: contra un rival en el aire manda el campo 13 y en el suelo el 14 (0 = golpe fuerte en el suelo).
- **Flags de ataque:** 0x2 medio, 0x4 bajo, 0x8 bloqueable en el aire, 0x10 imbloqueable, 0x80 agarre, 0x400 crash, 0x8000 empuje, 0x20000 (el que reduce el combo ×0,8), 0x80000 rompe guardia, 0x100000 golpea a todos, 0x200000 aturde, 0x400000 se puede rozar (graze).
- **Flags de pose:** 0x1 de pie, 0x2 agachado, 0x4 en el aire, 0x8 tumbado, 0x10 puede guardar, **0x20 cancelable**, 0x40 cancelable al golpear, 0x80 súper armadura, 0x400 graze, 0x800 guardando, **0x1000 invulnerable a agarres, 0x2000 a golpes cuerpo a cuerpo, 0x4000 a proyectiles** (los 0x7000 de la declaración de un hechizo), 0x10000000 y siguientes: otros.
- **Aplicación inmediata:** la ventana en que se puede usar una carta cancelando un movimiento es el flag 0x20 de la pose actual. Sustituyó a la regla por secuencias y dio exactamente los mismos resultados en las trazas.
- **Pendiente de aprovechar con los flags:** guardia (0x10/0x800), graze (0x400/0x400000), invulnerabilidades (0x1000–0x4000) y cancelación al golpear (0x40), en vez de reglas sueltas.

### Hechizo 201 (acción 601, coste 5): orbes 853 (reimu_hechizos2 igual hasta el paso 7488 de 9000)

- **Secuencia:** la 1 (en bucle) dura 62 pasos. Desde el paso 12 de la secuencia el espíritu del que lanza sube 6 por paso hasta 1000.
- **Orbes 853:** 10, uno cada 5 pasos desde (x + 18, y + 120), velocidad inicial 15. Tipo = n mod 3 (solo dibujo). Rumbos: −2,6° el primero y −2 + 36·n después (34, 70, 106, 142, −178, −142, −106, −70, −34). Medido y reproducido con error de 0,02 px.
  - **Giro:** hacia el rival (x, y + 100), 2° por paso hasta la edad 25 y 4,5° por paso desde la 26. Sin giro en el primer paso. El rumbo se guarda en el marco local del que lanza (no se puede deducir del signo de la velocidad).
  - **Velocidad:** frena 0,5 por paso (15 → 2,5 en 25 pasos) y luego acelera 0,75 por paso, sin tope.
  - **Golpe:** pose 0 los primeros 25 pasos (caja 32, 450 de daño) y pose 1 después (caja 64, 800). Tras golpear, se queda quieto 21 pasos y desaparece. Son los datos del PAT, sin ajustes.
- **Fallo conocido:** el 4.º golpe llega un paso antes en el motor (7488 contra 7489 en el original). Las posiciones de los orbes coinciden, así que el desfase está en las cajas del rival en ese paso. Evaluar los golpes tras actualizar al rival se probó y empeora (7476).
- **Sin modelar:** los proyectiles 890 (anclas) y 891 (explosiones de cada orbe) no tienen caja de ataque en el PAT, son solo visuales.

### Tanda con mazo propio (hechizos 209, 206 y 204) y cierre de hechizos2/3

Nueva herramienta: `oracle_record.py --deck` (Práctica con el primer mazo de Reimu cambiado temporalmente en `profile1p.pf`; se restaura al acabar). Los replays sintéticos (`make_rep.py` + `oracle_play.py`) también funcionan, pero en VS el rival es la IA y se mueve, así que no sirven para comparar paso a paso.

- **Trazas idénticas de principio a fin:** `reimu_hechizos2` (9063), `reimu_hechizos3` (9034), `reimu_hechizos4` (8789).
- **Bloqueo del medidor tras un hechizo:** dura mientras dura la acción del hechizo y 120 pasos más (con las cuatro trazas de hechizos). Sustituye al valor fijo anterior.
- **Se gastan las cartas** cuando a las poses invulnerables seguidas les quedan 43 pasos o menos (600 y 601: 42 desde su pose 2; 606: 43, un paso después de empezar su pose 6; 608: 40).
- **Hechizo 209 (acción 609, coste 2):** Reimu quieta; en la pose 5 sale una esfera grande (852) a (x + 228, y + 93) que golpea cada 8 pasos mientras Reimu esté en las secuencias 0 y 1 (la 1 dura 42, la 2 dura 26): 550 de daño, lanza con la 74. Primer golpe en el último paso del despertar del rival (199).
- **Hechizo 206 (acción 606, coste 4):** Reimu quieta; columna 856 sobre ella (±175 de ancho, 130 de daño). Secuencias de 92 (la 1) y 72 (la 2) pasos. El espíritu sube 6 por paso desde el paso 29 de la secuencia 1.
- **Hechizo 204 (acción 604, coste 2):** Reimu quieta; columna 854 durante 320 pasos (400 de daño, ±125 de ancho). Secuencia 2 de 61 pasos.
- **Sin comprobar:** los golpes de 206 y 204 (en la traza el rival estaba lejos). Hace falta una grabación con el rival al lado.
- Al acabar un hechizo con abajo pulsado pasa directo a agacharse; en Práctica el espíritu se rellena al acabar.

### Rival fantasma (puppet): Reimu como defensora, con el rival de la traza

`PUPPET=1 bash native/tools/simcheck.sh traza.tsv` (para VS contra la IA, p. ej. `deck_vs.tsv` o `reimu_basico.tsv`) toma de la traza el estado de P2 (posición, acción, secuencia, pose, vida) y sus objetos (posición, secuencia, pose), resuelve sus golpes contra Reimu con las cajas del PAT de Sanae y no compara las columnas `p2.*` (`trace_diff.py --ignore p2.`). Sin relleno de Práctica. Sirve para comprobar cómo recibe golpes Reimu sin modelar a un rival. `NT_PUPPET` y `NT_VS` son las variables que lee `sim`.

Con `deck_vs` (VS contra la IA, 8083 pasos) coincide hasta el paso 606 (antes de usar el modo, 286). Medido y reproducido:
- **Golpe de un proyectil de Sanae (805):** 250 de daño y lanzamiento 71 (vx −7,5, vy 14,5). Golpea otra vez cada 4 pasos mientras Reimu esté en parón (parón 5) hasta 4 golpes (250, 186, 174, 163). El golpe recibido en un paso anula el movimiento de Reimu en ese paso. Del segundo en adelante cuesta ×0,8 (sin explicar en los flags).
- **Empuje con un rival que se mueve:** se empuja a Reimu con la posición que tendría el rival sin empujar (la anterior más su velocidad); el rival no se mueve. Solape de 17 en 440: 8,5 cada uno. `bodies_touch` tolera 0,001 de error de coma flotante.
- **Despertar (199) con dirección pulsada:** pasa directo a andar (4 o 5) y ya se mueve en ese paso.
- **Pendiente:** el golpe del paso 606 (Reimu en el aire contra un proyectil 805 de secuencia 4 que no cuadra con las cajas del PAT). Algunos objetos del rival (secuencias 3, 4) tienen daño pero no caja de ataque en el PAT: falta saber cómo golpean.
- La ventana de solape del golpe de proyectiles del rival fantasma lleva 2 px de margen (provisional).

### Hechizos 214, 219 y 210 (reimu_hechizos5 igual en sus 9191 pasos) y reglas generales nuevas

- **Cuándo se gastan las cartas y empieza el parón de 40 pasos:** en la pose de la secuencia 0 que, junto con las anteriores, suma 40 pasos hasta la pose más larga (600 y 601: poses 2 a 5; 609 y 610: 0 a 4; 614: la 1; 619: la 3; 604, 606 y 608: la de 40). En el 604 y el 606 se gasta un paso después de empezar esa pose, sin motivo conocido. Sustituye a la regla anterior.
- **El rival se actualiza en el paso en que empieza el parón** si no está en parón de golpe ni tumbado (98, 199) y, quieto, solo si cambia de pose ese paso (hechizos2 7369, hechizos5 3202, 4858).
- **Espíritu que devuelven los hechizos:** +6 por paso a partir de N pasos desde la carta: 600 a los 80, 601 a los 70, 606 a los 85, 610 a los 80, 614 a los 82.
- **Bloqueo del medidor tras un hechizo:** mientras dura la acción y 120 pasos más (todas las trazas).
- **Búfer de la carta pulsada:** 15 pasos (la carta se usa en cuanto se tienen las que cuesta: pulsada con dos cartas, se lanza al robar la tercera, hechizos5 6169 → 6177).
- **Hechizo 214 (acción 614, coste 3):** tres saltos hacia el rival (vx 6, vy 10, gravedad 1,25; 2 pasos de seq 3 entre saltos) y después una patada de dos golpes (750, y 1200 → 891 con ×0,8 sobre un rival ya lanzado). La patada: seq 5 con vx 6 y vy 18,5, gravedad 0,5 (0,1 si la pose de antes era la 6 o la 7), vx 3 desde la pose 6; seq 7 al aterrizar. Sin golpe, avanza ya en el primer paso de cada fase.
- **Hechizo 219 (acción 619, coste 5):** Reimu quieta, siete sellos (869) que giran alrededor (órbita aproximada, sin daño en la traza). Secuencias de 21 (la 1) y 8 pasos.
- **Hechizo 210 (acción 610, coste 4):** Reimu quieta, campo (859) 122 pasos, sin daño. Secuencia de 62 pasos.
- **Empuje al empezar el despertar del rival (98 → 199):** empuja ese mismo paso (hechizos5 6283), con las posiciones ya recortadas a la pared.
- **Pared:** la reacción 77 no pierde vx al llegar a la pared (solo 71 y 72).
- **Pendiente:** los golpes del 619, 604 y 606 (sin rival cerca en las trazas), el hechizo 207 (no salió) y las habilidades alternativas (reimu_hechizos6 en grabación).

## Cartas 104 a 111 (reimu_alternas), 12 de noviembre de 2026

- Con abajo pulsado, cualquier carta 104–111 lanza la acción 690 (59 pasos, sin efecto visible en Práctica). Sin abajo: 104–107 → 505, 525, 545, 565; 108–111 → 510, 530, 550, 570.
- 525 (variante de la 214): estática, a los 22 pasos −200 de espíritu y +50 de medidor; secuencia 1 de 12 pasos, secuencia 2 de 52, luego la 3. Los orbes 816 (junto al rival, posiciones medidas) aún no golpean.
- 565 (variante de la 623): salto corto (vx 10, vy 2, gravedad 0,75), avanza a 10 por paso con golpe de 450 hasta 250 px del origen, y frena 0,4 por paso. Contra un rival lanzado el golpe lleva ×0,8.
- 550: a los 5 pasos −200 y +50; termina al acabar la secuencia 0. 530: a los 18 pasos; secuencia 1 de 19 pasos.
- 510 (variante de la 236): salta la secuencia 1; a los 19 pasos salen dos proyectiles 812 (15 px/paso a ±20°, −1,5 por paso desde el paso 12, caja ±43, 300 de daño, reacción 52 con vx −25); la secuencia 3 dura 11 pasos.
- El robo de carta espera si el atacante queda en parón por su golpe (alternas 3427).
- 505: línea de tiempo igual (pago a los 16 pasos, secuencia 3 → 4 a los 47), pero su ráfaga de objetos 811 (caja −105..50, 90 de daño, nivel 2, lanzamiento 74) no está modelada. Medido: golpea 1 vez en 8046, 2 en 8047, y después 1 y 2 alternando cada 3 pasos (8049/8050, 8052/8053…), la velocidad del objeto central baja a ×0,1 dos pasos después de golpear y vuelve a ×0,5 cada 3 pasos.
- Pendiente: la onda de 2B contra el rival pegado a la pared (alternas 3566, el original no golpea con solape de 1,3 px). Variable de exploración `NT_WALLWAVE=1` para saltarlo; no hay regla real.
- Estado: reimu_alternas idéntica hasta el paso 8046 con `NT_WALLWAVE=1`.

### Actualización (misma jornada): 505 y reglas nuevas

- Ráfaga 811 de la 505 modelada: tres proyectiles (centro a la velocidad base, laterales a base−2 con ±10°), caja −105..50, 90 de daño, cada uno vuelve a golpear a los 3 pasos (enfriamiento 2), tras golpear el nivel de velocidad baja a ×0,1 dos pasos después y ×0,5 cada 3; dejan de golpear a los 24 pasos. Cada golpe deja el bit de reducción ×0,8 y parón del defensor (campo 8). Velocidad base 25 con espíritu 1000 y 26 con 800 (hipótesis).
- Golpe con reacción de lanzamiento aunque el nivel sea 2 si el campo 14 no es 0 (811: 74 con vx −20, vy 12,5).
- Lanzado contra la pared en la que ya está: pasa directo al rebote 78 (alternas 8072).
- El rival en acción 3 (levantarse) también se gira hacia Reimu.
- El ×0,8 sobre un rival lanzado (con algún golpe previo) vale para 614, 565 y la ráfaga 811 de la 505 (la onda no deja bit propio: rompía hechizos2).
- Onda ya en reptación (≥10 pasos) no golpea a un rival en acción 0 pegado a la pared (alternas 3566). Regla provisional compatible con las 7 trazas.
- reimu_alternas idéntica hasta el paso 8374 de 8983 (diferencia de 2 puntos de vida en el primer golpe de la 505 con el rival ya en combo: se queda en 135 del original frente a 137 del nativo).

### Hechizo 607 (reimu_hechizos6, lanzamiento en 2785): lo medido

- Acción 607 de 192 pasos (2785 a 2977); ni la acción 607 ni los objetos 857 tienen caja de ataque en el PAT. Solo la secuencia 3 de 857 trae datos de impacto (500 de daño, 950 ‰, nivel 11, lanza con la reacción 71) y no tiene caja: hay que averiguar cómo el original aplica esos golpes.
- Objetos: 857 secuencia 0 (aparece en 2851, velocidad 8,5), secuencia 1 (2870, velocidad 0,7425, y a partir de 2982 sale en abanico), secuencia 3 (decenas, en órbitas amplias fuera de pantalla). Hay hasta 104 objetos a la vez.
- Vida del rival (en reposo, lying 199 → 71): −1218 (2913), −324 (2914), −304 (2926), −286 (2939), −269 (2952), −254 (2968); desde el segundo, razón 0,94 por golpe. Rival lanzado con reacción 71 hasta 1240 (pared).
- Pendiente: de dónde sale el golpe, el trazado de las órbitas y la secuencia de golpes.

### Traza corta reimu_505corto (mazo 104×4, 106×4, 111×4, 107×4, 105×4; script de hechizos2 hasta el paso 4300)

- La 505 (3078) con rival en combo coincide en vida y medidor: el desfase del paso 8374 de reimu_alternas no sale de la ráfaga en sí.
- 545 (carta 106, variante de la 421): seq 0 de 22 pasos y seq 1 de 5 en el suelo; en la seq 2, −200 de espíritu y salto a y=160 con vx 5, vy 10, gravedad 0,5; la seq 3 dura 10 pasos contando el de entrada y da +50 de medidor; al acabar la seq 4 cae (acción 9) y aterriza en la acción 1 si se mantiene abajo (si no, en la 10).
- Un rival lanzado que ya está en el suelo (y ≤ 0, vy ≤ 0, vx = 0) no recibe golpes cuerpo a cuerpo: pasa a 97 en ese mismo paso (505corto 4079).
- 565 sin acertar: tras la seq 1 sigue un arco de salto (seq 4 a 7) en lugar de la seq 8; sin modelar. Moverse empujando al rival reduce el avance a 5 por paso.
- reimu_cerca 1141: probé usar la caja de cuerpo de la pose siguiente; la caja de colisión es la misma (±20) en las poses 5 y 6, así que no era eso.

### 565 sin acertar y ráfaga 811 hacia la izquierda (reimu_505corto 4079-4420)

- 565 contra un rival en el suelo (97 o 98): la seq 1 dura 11 pasos (el de aterrizaje cuenta) y sigue la 2 (4 pasos), la 3 (6), la 4 (salto: y=10, vy 10, gravedad 0,5, vx −0,25 por paso, 23 pasos), la 5 (caída) que al tocar el suelo en ese mismo paso pasa a la 6 (16 pasos, cuenta el paso de aterrizaje como primer fotograma), y termina de pie o agachada si se mantiene abajo. Contra un rival de pie la seq 1 sigue hasta el golpe o 250 px.
- Los proyectiles 811 golpean con la pose que tendrá el rival tras avanzar su animación en ese paso, fijada una vez antes de los golpes (los tres golpean a la vez), y su caja se refleja si Reimu mira a la izquierda.
- Aterrizar de una caída (acción 9) con abajo pulsado deja en la acción 1.
- Pendiente: con el rival lanzado tras una onda (4420), el original hace 193 de daño con tres golpes y el nativo 204 (≈ tasa 0,85 en lugar de 0,90). En el paso 8374 de reimu_alternas la tasa del original es 0,88. Parece que al original le falta o le sobra algún golpe previo en la cuenta de proración del combo (la onda 807 es la sospechosa).

### Proración en 505corto 4420 (medido)

- Secuencia de golpes en el aire (rival lanzado por una onda a 4403): 4420 = 193 con tres golpes a la vez (≈ 66+64+63), 4423 = 167 con otros tres (≈ 56 cada uno). El nativo da 204 y 191. El original baja más rápido que ×0,98 por golpe (≈ ×0,953 entre rondas de un golpe) y su primera ronda es un 5 % menor.
- En el paso 8374 de reimu_alternas la primera ronda es un 1,5 % menor y las siguientes un 12 % menores.
- En el primer lanzamiento de la 505 sobre un rival de pie (8046) el nativo coincide exacto, así que la discrepancia aparece cuando el rival ya estaba en el aire por una onda 807. Hipótesis a probar con una traza propia: la onda deja una reducción mayor que 900 ‰ cuando el rival está en el aire, o hay un tope mínimo de tasa.

### Intento de aislar la proración (reimu_onda3)

- Grabé tres 2B seguidas (script `reimu_onda3.txt`): las pulsaciones del combate empiezan hacia el paso 625 de la traza (el script cuenta desde ~265 pasos antes) y una 2B no se puede repetir hasta pasados ~37 pasos, de modo que la segunda onda llega cuando el muñeco ya ha caído (su vuelo dura 26 pasos). No sirve para medir golpes en el aire desde lejos. La traza coincide con el nativo (1092 pasos).
- Para aislarlo hace falta un golpe suelto *dentro* de los 26 pasos del vuelo: acercar a Reimu al muñeco (≈ 150 px) antes de la 2B y usar un proyectil rápido o una carta, o grabar el mismo escenario con una carta 100 (236, dos amuletos).

### Esfera 815 (214) y grabación reimu_505largo

- Grabé `reimu_505largo` (mazo 104×4, 100×4, 101×4, 102×4, 103×4; script de hechizos2 hasta el paso 6500). Casts: 520 (3133), 500, 690, 505 (4123), 560, 520, 500, 690, 540, 560.
- La esfera 815 no desaparece a los 34 pasos si no ha golpeado dos veces: espera al rival (aquí golpea a los 50 pasos, cuando el muñeco acaba de despertar) y golpea en cuanto solapa, con 6 pasos mínimo entre golpes y un máximo de dos; usa la postura del rival con la regla del último paso del despertar. reimu_505largo coincide ahora hasta el 3219; ahí el segundo golpe sobre el rival ya en el aire (74) no se produce en el nativo.

### Niveles de habilidad, bits de reducción y redondeo (16 de noviembre)

- **Niveles de habilidad**: cada carta de habilidad usada (lanzada o con abajo, acción 690) sube un nivel la ranura de su habilidad (236, 214, 421, 623), hasta 4. Usar una variante distinta de la que tiene la ranura (básica 100–103, alternativa 104–107, segunda alternativa 108–111) la deja en nivel 1. El daño de la habilidad lanzada con carta lleva ×(1 + 0,1·nivel) (antes, un ×1,1 fijo) y la velocidad base de la ráfaga 811 es 24 + nivel. Esto explica el antiguo desfase del paso 8374 (la segunda 505 iba a nivel 2).
- **Bits de reducción ×0,8**: la onda 807 deja su propio bit (2) y los golpes con la bandera 0x20000 (2C, esfera 815, ráfaga 811) el bit 1; cada bit activo multiplica ×0,8. Sustituyen a las reglas sueltas de "amuleto contra rival lanzado" y de la 565/505; se mantiene la de la patada de la 614.
- **Esfera 815**: golpea en cuanto solapa, con 6 pasos entre golpes; dos golpes seguidos como máximo salvo que otro golpe se cuele entre medias; vive 13 pasos tras su primer golpe (o 120 si no golpea).
- **Ráfaga 811**: seis golpes por proyectil como máximo (sustituye al límite de edad).
- **Ondas**: golpean con la postura del rival según la regla del último paso del despertar (alternas 8500).
- **Redondeo**: el motor fija `fesetround(FE_UPWARD)` en cada paso, como el x87 del original; arregla el aterrizaje de 505largo 4212 (vy 12,5−0,8 = 11,7001) y no cambia ninguna traza anterior.
- Estado: reimu_alternas idéntica en sus 9065 pasos; reimu_505largo hasta 5186; reimu_505corto hasta 4489 (rebote de la 97 en el suelo: el original da vx −9,99999 y vy 8,5 donde el nativo da −10 y 9; probé usar la vy del paso anterior y rompe todas las trazas).

### Abierto tras el 16 de noviembre

- Rebote de la 97 en el suelo: tabla de 40 casos (script `artifacts/oracle/bounce.py`). La vy del rebote ×2 suele ser ceil(|vy al aterrizar|), pero falla en 11,15 → 11, 17,1 → 17, 33,9 → 35, 14,9 → 16 y 4,25 → 4; probé la vy del paso anterior y la energía (vy² + 2·g·y): ninguna cuadra todos.
- 505largo 5186: dos amuletos 810 de un 236 de nivel 2 a la misma x; el original da el golpe del de arriba un paso después (5187). Probé usar la postura nueva del rival tras el primer golpe y márgenes verticales de 1,5 a 3 px: nada cambia o rompe reimu_236/basico_objs.

### Rebote de la 97: código original (17 de noviembre)

Con el host de vigilancia (`recomp/build_host.py --watch`, `T123_WATCH`, `recomp/watch_map.py`; envoltorio `native/tools/watchrun.py`) la velocidad del rebote la escribe `f_00483f40` en 0048527e/00485288. Al aterrizar lanzado (0048461e y siguientes) guarda en +0x7d0/+0x7d2 `(int16)_ftol(vx)·100` y `(int16)_ftol(vy − gravedad)·100` (la vy con la gravedad de ese paso ya restada). El rebote pone vx = +0x7d0·K y vy = −(+0x7d2)·K con K = 0,005f leído como double. Transcrito así en `update_launched`/`update_down`: reimu_505corto queda idéntica entera y no cambia ninguna otra traza.
- Cartas 100–103 con abajo pulsado: también sale la 690 (solo sube el nivel), como las 104–111 (w505largo 3840).
- 570 (carta 111): seq 0 en el suelo; seq 1 salta con vx 12,5 (−0,1/paso) y vy 14 (−0,75/paso); al entrar en la 2 (vx −0,1, vy −0,25 fija) −200 de espíritu y +50 de medidor, y planea 32 pasos con vx −0,25/paso; seq 3 y 4 caen con −0,5/paso hasta tocar el suelo; seq 5 y termina (w505corto 3510-3596).
- j2B (406, abajo+B en el aire): vx 1 y vy −2,5 fija; seq 3 cae con −0,35/paso; al tocar el suelo seq 8 y termina. Al entrar en la seq 2 gasta 200 de espíritu y lanza amuletos 800 dirigidos hacia abajo que se clavan (seq 1/2): sin modelar (w505corto 4255).
- Las grabaciones de Práctica no son reproducibles entre sí (el original diverge de una ejecución a otra), así que cada traza con vigilancia se compara consigo misma.
- Amuletos del j2B modelados: al entrar en la seq 2, −200 de espíritu y 5 amuletos 800 cada 3 pasos, desde (66, y + 77,5) a 42,6° hacia abajo y 5° más cada uno; golpes iguales al original (w505corto 4256-4268).
- Empuje con Reimu en el aire (w505corto 4272): el original solo corrige el solape previo al paso (0,298 cada uno) y no hace la segunda pasada tras moverse; quitar la segunda pasada en el aire rompe 8 trazas. Pendiente de leer el código del empuje con el host de vigilancia (hace falta una grabación reproducible).

### Multiplicadores de daño del original (f_00463f50, leído) y trazas reproducibles

- Trazas nuevas con el host normal recompilado (escriben `# mt0`) y reproducibles con `native/tools/keysrun.py` (inyecta p1.keys y restaura el MT): n505corto y n505largo.
- f_00463f50 multiplica: ataque × defensa × tasa del combo (+0x4b0) × vida (0,7 + 0,3·vida/máx si no está llena) × nivel de habilidad (1 + tabla[+0x6a4 + nivel]/10) × campos +0x544/+0x548 según los flags 0x1000/0x800 × bits de +0x4ad: 1, 2 y 4 → ×0,8 cada uno; 8 → ×0,85; 16 → ×0,925.
- Quién pone los bits 8 y 16: f_00487ba0/f_00487be0 (bit 8) y f_00487b60 (bit 16), llamados desde el código de Reimu al empezar habilidades (0x1f4, 0x221…) y hechizos (0x258, 0x262…) cuando su segundo argumento es ≥ 10. Modelo actual: habilidad lanzada con carta con el rival ya en combo → ×0,85 hasta que acabe el combo (n505largo 3351: 793 en vez de 933). El de los hechizos queda sin activar: aplicarlo igual rompe usocarta 1919 (falta saber qué es ese argumento).
- Giro: Reimu también se gira hacia el rival en la acción 1 (agacharse); la 520 termina agachada con abajo pulsado; el temporizador de la 565 sin acierto cuenta desde el aterrizaje aunque el rival aún no esté en el suelo.
- Estado: n505corto (4580) y n505largo (6701) idénticas enteras.
- Bits 8/16 (×0,85 / ×0,925): el argumento que mira f_00487ba0/f_00487b60 sale de la bandera 0x20 de la pose desde la que se lanza (f_004ae670). La pose de pie también lleva 0x20, así que el modelo exige además que Reimu esté en un ataque (acción ≥ 300). Ahora se aplican a habilidades y a hechizos lanzados con carta desde un ataque; las 20 trazas siguen verdes.
- n607 (mazo 207×4, 100–103, 200, 201, 208, 209 ×2; script de hechizos2 hasta 5000): hechizo 607 en 3088; golpes al rival en 3202 (−1554), 3213, 3224, 3238, 3251, 3267, 3268. Pedida al host la pila de llamadas en el vigilante para localizar la rutina del objeto 857 que aplica esos golpes.
- 607 (w607, vigilado con pila): en 3202 hay 4 impactos en el mismo update (491, 373, 354, 336 → 500 de base × vida, 950 ‰ por golpe y ×0,8 desde el segundo). La cadena es la colisión genérica de la batalla: 00482838 → f_0047d0d0 → f_0047c860 → f_0047c770 → f_0047a5b0 (prueba de cajas) → f_0047aa50 (aplica el golpe). Los 857 de la seq 3 no tienen caja de ataque en el PAT, así que la caja debe ponerla el código del objeto en tiempo de ejecución: siguiente paso, leer de dónde saca la caja f_0047a5b0.
- Cajas en tiempo de ejecución (f_0047a5b0): el atacante tiene un array de cajas de ataque en +0x1cb (cuántas) y +0x220 (16 bytes cada una, enteros en coordenadas de mundo), con un puntero opcional de rotación en +0x320; el defensor tiene +0x1cc y +0x1d0. Las cajas de ataque se prueban con f_0047a110 (con rotación) o f_00479e10, y las de cuerpo con un solape de enteros. Pedido al host un volcado de esos arrays de los 857 en n607 3195-3203.
- Caja propia del objeto (b607x): con +0x1b0 no nulo, la estructura apuntada lleva una caja {0, −h, largo, h} en enteros y un ángulo en grados (int16, palabra 4), y el juego la gira (+0x320 apunta a la caja girada). En el 607 los 857 de la seq 3 son rayos: 6 anillos de 4 alrededor del centro (498, 120) (ángulos de posición separados 90°), con ángulo del rayo fijo por objeto (−135, −45, 45, 135 en el primer anillo; −110, −20… en el segundo), largo que crece 1 por paso (100, 237, 337, 433, 528, 624 en 3195) y medio ancho 20 (14, 4 en los últimos). Los pares de la seq 1 marcan la posición y se alejan del centro (0,74 por paso en el primer anillo). Pendiente: la trayectoria de cada anillo y la prueba de solape caja girada contra cuerpo (f_0047a110 / f_00479f00).
- Código de la caja de los rayos: f_004b0e40 (fijar caja propia: x0, y0, x1, y1 ordenados, ángulo y dos palabras más) llamada desde f_004b1070 (actualización de objetos de Reimu) en 004b6f4b y 004b976f con caja (0, −_ftol(+0x120·K1), _ftol(+0x378), _ftol(+0x120·K2)) y ángulo _ftol(*[+0x35c]); +0x120 es una escala que sube cada paso hasta 1. Siguiente: transcribir el caso 857 de f_004b1070 (nacimiento, trayectoria, +0x378 y +0x35c).
- Caso 857 secuencia 3 (rayo) en f_004b1070, 004b9600–004b97fa: copia la posición de su padre (+0x39c, el 857 de la seq 0/1) y fija su largo +0x378 = 2·f(45)·largo del padre (f = 0x4096a0, seno o coseno en grados); +0x37c baja cada paso; la escala +0x120 sube 0,1 hasta 1 y se fija la caja (0, −20·escala, largo, 20·escala) con el ángulo *[+0x35c]. Golpe: +0x194 = 1 habilita; tras golpear (+0x190) cuenta +0x36e hasta 20 pasos y vuelve a habilitar. Al apagarse (+0x36c ≥ 1) la escala se multiplica por [0x8581d8] y a los 12 pasos muere. Pendiente: la seq 0/1 (004b9300–004b95fb, 004b981c…), que lleva el radio +0x378 y el ángulo.

### deck_vs 805-809 con el vigilante sobre el P1 (wdeck_vs)

- Los volcados de cajas van un paso por delante de las filas de la traza: lo que la traza llama 804 es el volcado 805.
- Cajas del original: enteras, posición redondeada + desplazamientos del PAT, solape estricto (f_0047a5b0). Las balas 800 del anillo de Sanae llevan rotación y escala: la misma pose 0 de la seq 0 da 20×20 en una bala y 18×18 en otra ([x−8, x+10]), así que hay que girar y escalar la caja del PAT antes de redondearla. Con eso, en el 805 solo una bala toca la caja de Reimu (la otra queda a 1 px), y en el 809 tocan tres.
- Las cajas de cuerpo de Reimu sí cambian ya en el paso siguiente al golpe (3 cajas de la pose 57 en el volcado 806).
- Variables de prueba en battle.c (desactivadas por defecto): NT_INTBOX (cajas enteras para las 800), NT_MULTI (sin límite de un golpe por paso), NT_KEEPBOX, NT_MG. Con cajas enteras sin girar ni escalar se queda en el 809.

### Cajas giradas del original (f_00465e10, f_004643c0, f_00464200)

- f_00465e10 construye cada paso las cajas en el objeto: n de ataque (+0x1cb) y de cuerpo (+0x1cc) desde el frameData (+0x6c/+0x70 y +0x5c/+0x60, 16 bytes por caja). Cada caja de ataque puede traer en el PAT 16 bytes extra (lista +0x78/+0x7c del frameData): es la caja girada ya hecha, que se copia (reflejada si dir < 0). Si la pose lleva la bandera 0x400000 y no trae esos datos, la caja se gira en tiempo de ejecución con f_004643c0(caja, ángulo = _ftol(+0x12c), _ftol(+0x10c), −_ftol(+0x108), salida AABB, salida girada) y se pasa al mundo con f_00464200.
- f_00464200: caja de mundo en enteros = _ftol(floor(x)) + izq/der (si dir = 1; reflejada si no) y _ftol(floor(y)) − arriba/abajo, todo con floor (0x8213b0) y _ftol.
- f_004643c0: seno y coseno salen de una tabla de 3600 floats en 0x89c020 (pasos de 0,1°; 0x4096d0 = T[|10·a| mod 3600], 0x4096a0 = T[|10·a − 900| mod 3600]), con el ángulo en grados enteros. Gira las 4 esquinas alrededor del pivote (+0x10c, −+0x108) con _ftol por término y guarda la AABB y el rectángulo girado (ancho·cos, …). Hay 4 ramas según el signo de seno y coseno.
- El nativo lee hoy los 16 bytes extra de las cajas de ataque del PAT y los descarta (`boxes(..., extra)` en pattern.c): hay que guardarlos.
- Pendiente: transcribir f_004643c0 entero (4 ramas), la prueba girada f_0047a110/f_00479f00, y conservar los 16 bytes extra del PAT. Con eso se resuelven deck_vs 809 y los rayos del 607.
- f_004643c0, argumentos (por el código de llamada en 004661cc): caja del PAT (izq, arriba, der, abajo), ángulo = _ftol(+0x12c), cx = _ftol(+0x108), cy = −_ftol(+0x10c), salida AABB y salida "rectángulo girado". s = T[|10a − 900|] (seno), c = T[|10a|] (coseno). Rama s ≥ 0, c ≥ 0 (00464415):
  x0 = ftol((izq−cx)·c) − ftol((abajo−cy)·s) + cx; y0 = ftol((izq−cx)·s) + ftol((abajo−cy)·c) + cy;
  x1 = ftol((der−cx)·c) − ftol((arriba−cy)·s) + cx; y1 = ftol((der−cx)·s) + ftol((arriba−cy)·c) + cy;
  girado = (ftol(alto·s), −ftol(alto·c), ftol(ancho·c), ftol(ancho·s)) con alto = abajo − arriba, ancho = der − izq.
  Las otras tres ramas están en 00464553 (c < 0) y 00464691 (s < 0), líneas 133–450 de la extracción.
- Sanae 800 (seq 0, pose 0) lleva la bandera 0x400000 y caja [−10, −10, 10, 10] sin datos extra: se gira en tiempo de ejecución con su +0x12c.
- pattern.c guarda ya los 16 bytes extra de las cajas de ataque (attack_rot/attack_has_rot); ninguna traza cambia.
- f_004643c0, las cuatro ramas (pila x87: st1 = seno, st2 = coseno al multiplicar; ftol trunca):
  - s ≥ 0, c ≥ 0: (x0, y0) desde la esquina (izq, abajo) y (x1, y1) desde (der, arriba), como arriba.
  - s ≥ 0, c < 0: x0 = ftol((der−cx)c) − ftol((abajo−cy)s) + cx; y0 = ftol((der−cx)s) + ftol((abajo−cy)c) + cy; x1 = ftol((izq−cx)c) − ftol((arriba−cy)s) + cx; y1 = ftol((izq−cx)s) + ftol((arriba−cy)c) + cy; girado = (−ftol(ancho·c), −ftol(ancho·s), ftol(alto·s), −ftol(alto·c)).
  - s < 0, c ≥ 0: x0 = ftol((izq−cx)c) − ftol((arriba−cy)s) + cx; y0 = ftol((izq−cx)s) + ftol((arriba−cy)c) + cy; x1 = ftol((der−cx)c) − ftol((abajo−cy)s) + cx; y1 = ftol((abajo−cy)c) + ftol((der−cx)s) + cy; girado = (ftol(ancho·c), ftol(ancho·s), −ftol(alto·s), ftol(alto·c)).
  - s < 0, c < 0: x0 = ftol((der−cx)c) − ftol((arriba−cy)s) + cx; y0 = ftol((der−cx)s) + ftol((arriba−cy)c) + cy; x1 = ftol((izq−cx)c) − ftol((abajo−cy)s) + cx; y1 = ftol((izq−cx)s) + ftol((abajo−cy)c) + cy; girado = (−ftol(alto·s), ftol(alto·c), −ftol(ancho·c), −ftol(ancho·s)).
- f_00464200 (a mundo, enteros): con dir = 1, x0 = ftol(floor(x)) + caja.x0, x1 = ftol(floor(x)) + caja.x1, y0 = caja.y0 − ftol(floor(y)), y1 = caja.y1 − ftol(floor(y)); con dir ≠ 1, x0 = ftol(floor(x)) − caja.x1, x1 = ftol(floor(x)) − caja.x0, y0 = caja.y1 − ftol(floor(y)), y1 = caja.y0 − ftol(floor(y)).
- Pedido al host el volcado de +0x12c, +0x108, +0x10c, la velocidad y el rectángulo girado de las balas 800 de deck_vs, y entradas de la tabla 0x89c020, para comprobar la transcripción antes de meterla en el motor.
- Comprobado con wdeck_vs2: la tabla 0x89c020 es cos(i·0,1°) en float; el ángulo de las balas 800 (+0x12c) va con su velocidad (−2,83° con v = (14,98, 0,73), −4 con (14,96, 1,05)) y el pivote es (0, 0). La "floor" de f_00464200 (0x8213b0) redondea hacia arriba (frndint con el x87 en +∞): ceil(75,5) = 76, ceil(91,02) = 92. Con rot_box + world_ibox (en battle.c) las cajas nativas de las 800 salen idénticas a las del original caja a caja.
- Pero con las cajas exactas deck_vs cae del 809 al 806: en el original la bala que golpea en 805 vuelve a golpear en 806 ya en la secuencia 3 (sin caja en el PAT) porque conserva la caja de antes (las cajas se reconstruyen con retraso: f_00465e10 solo recuenta si cambia el frameData, y el volcado muestra n=1 en la seq 3). Probado: caja de la seq 0 en la seq 3 + 2 golpes por bala + sin enfriamiento → 807. Falta reproducir exactamente cuándo se reconstruyen las cajas (en qué punto del update de cada objeto se llama f_00465e10).
- Queda tras NT_NEWBOX (con NT_S3, NT_H800, NT_MULTI, NT_OBJNEXT para las pruebas); por defecto sigue el modelo anterior (809).

### Caja vieja de las balas 800 (wdeck_vs3)

- `f_00465e10` (reconstrucción de cajas) se llama desde la prueba de golpes (`0047d37b`), solo si el objeto tiene `+0x190 == 0` y `+0x194 > 0`. Si no se llama, el objeto conserva la caja, el frameData y el número de cajas anteriores.
- La bala 0366c0c0 pasa a la secuencia 3 (sin caja) y en el 806 golpea con la caja que calculó en el 804, `[66,−120,86,−100]`.
- Motor (con `NT_NEWBOX=<espera+1>`):
  - cada bala 800 guarda su caja y su pose (`cb`, `cpose`);
  - al pasar a una secuencia sin caja usa las guardadas;
  - el emparejamiento de fantasmas admite el paso de la seq 0 a la 3 y separa los objetos con velocidad cero.
- Corregido: `MAX_OBJECTS` y el lector de trazas cortaban en 32 objetos (deck_vs 806 trae 37) y se perdían balas.
- Resultado: con `NT_NEWBOX=2 NT_H800=2` deck_vs llega a 807. 804, 805 y 806 coinciden.
- En el 807, en el motor, la bala 0366d980 (golpeó en el 805) vuelve a golpear con su caja vieja; en el original no golpea nada en el 807 ni en el 808. Falta el significado de `+0x190` y `+0x194` (contador de golpes de la bala) para cerrarlo.
- Por defecto sigue el modelo anterior (809).
- Con wdeck_vs4 (`+0x190`/`+0x194`) quedó resuelto:
  - cada bala 800 golpea **una sola vez**: `+0x194 = 1`, y al golpear pasa a `190 = 1` y `194 = 0`;
  - varias balas pueden golpear en el mismo paso (809: tres × 87 = 261);
  - el solape de cajas enteras es **inclusivo**: en el 806, `[68,−154,86,−136]` golpea a `[25,−135,83,−76]`.
- La caja vieja de la seq 3 no hace falta para estos golpes, pero se mantiene. Ahora es el modelo por defecto; `NT_OLDBOX` vuelve al anterior.
- deck_vs pasa de 809 a **832**, donde Reimu sale del aturdimiento con 301 y el motor la deja en 0.
- Búfer de A al salir del aturdimiento (50/57…): si al acabar la reacción A lleva pulsada 1-3 pasos, el 5A sale en ese mismo paso (deck_vs 832). deck_vs llega a **1098**: Reimu tumbada pierde 50 por paso durante 10 pasos sin objetos de Sanae (pendiente de vigilancia).
- deck_vs 1098 es un **efecto de clima**: en el handler común f_00483f40, caso 004852a0 (acción 98, tumbado), si `[+0x52c] == 0xf` el contador global `[0x8971cc]` baja 10 (si es mayor que 10) y la vida baja 50 por paso, sin bajar de 1. En deck_vs son 1098-1107; el paso de entrada en 98 no resta. El motor aún no tiene clima: hacen falta las columnas de clima en la traza.
- Clima en el motor: `sim.c` lee la columna `weather` de la traza (`activo/mostrado/contador/alto;p1 +0x52c;p2 +0x52c`) y pasa a cada luchador el +0x52c del paso anterior. Con la regla del clima 15 en la acción 98, deck_vs_w llega a **1157**. Ahí Sanae 305 (nivel 2) deja a Reimu en 51 con vx −20, y el motor la deja en 57 con vx −15; falta la rama.
- Reacción en el suelo (f_0047aa50, 0047accd-0047ad05): acción = 0x38 + campo 19 si el frame atacante tiene el bit 1 de +0x50 (`attack_flags`); si no, 0x32 + campo 19. La rama del defensor agachado (0x3e + campo 19) queda sin modelar. Sanae 305 (sin el bit, campo 19 = 1) → 51 con vx −20. deck_vs_w llega a **1345** (espíritu). `NT_OLDREACT` vuelve al modelo anterior.
- Recuperación de espíritu fuera de Práctica (f_00463aa0, llamada desde f_0046a330):
  - el gasto (f_0047a9e0) pone la espera +0x4a2 a su parámetro como mínimo (45 en la 400);
  - cada paso, con espera, esta baja 1; sin espera, el espíritu sube +6 (+12 con clima 4), hasta el tope +0x4a0;
  - hay bonificaciones por +0x560 que el motor no modela.
  En el motor la espera es 45 y se pone al detectar una bajada de espíritu en el update. deck_vs_w llega a **1357**.
- Caja girada contra caja sin girar (f_00479e10):
  - A es la caja girada en mundo (+0x220) y R el rot de f_004643c0, que da dos vectores de lado por rama: rama 1 `(H·cos, −H·sen, W·sen, W·cos)` y las otras, giradas 90°.
  - Primero comprueba `A1+R1 < B3`, `B1 < A1+R3`, `A0 < B2` y `B0 < A2`; después 4 productos cruzados.
  - Comprobado: 42° → [14,−13,13,14]; 0° → [20,0,0,20]; −2,8° → [0,−19,19,0].
  - Las cajas de los volcados van un paso por detrás: se recalculan dentro de la prueba.
- Con parón, la recuperación de espíritu no se hace ese paso, porque va después de la prueba de golpes. deck_vs_w llega a **1362**.
- En la prueba de las balas, la caja del defensor usa su x ya pegada a la pared (wdeck_vs12 1362: B0 = 25, no 12). deck_vs_w llega a **1388**: un objeto de Sanae (probablemente 806 seq 4, sin cajas en el PAT y con caja a medida de +0x1b0) golpea a Reimu, 461 → 53.
- 806 seq 4 de Sanae: caja a medida (+0x1b0) de ±58 sin giro, un golpe por objeto (wdeck_vs13).
- Contraataque (f_0047aa50, 0047ab84-0047ac3f): si la pose del defensor tiene el bit 0x40 de +0x4c y el ataque el 0x400 de +0x50, la reacción sube un nivel (máximo 3). El daño ×4/3 es provisional: cuadra con 400 → 461 en deck_vs 1388, pero el multiplicador sin localizar. La reacción de nivel ≥3 en el suelo pasa a ser también 0x32/0x38 + campo 19. deck_vs_w llega a **1392**.
- La caja a medida del 806:4 crece: medio lado = 36 + ⌈2·edad/3⌉, con la edad contada desde que el objeto aparece (en deck_vs nace en el 1355; en 1385-1392 da 56..61). deck_vs_w llega a **1572**, la primera guardia de Reimu.
- Guardia (provisional): tipo según f_00469f70 y acción según f_0047c590.
  - Condiciones: el ataque no tiene el bit 0x10 de +0x50, la pose del defensor tiene el 0x10 de +0x4c, atrás pulsado y en el suelo.
  - Acción 0x96 + campo 19 (de pie) o 0x9a + campo 19 (agachado); 0x8f si se rompe la guardia (f_0047bf90, sin modelar). Sin daño.
  - Movimiento: pose 0 con vx −10; desde la pose 1, vx +0,6 por paso; al acabar, de pie (deck_vs 1572-1597).
  - Faltan las ramas de la IA (+0x7cc == 3) y +0x754/+0x758.
- Al salir del aturdimiento, una dirección horizontal pulsada (sin abajo) se procesa ese mismo paso (deck_vs 1690: 51 → 5). deck_vs_w llega a **1836**.
- Contraataque: el daño base ×4/3 se trunca antes del resto de multiplicadores (1388: 533 × 0,866 = 461; 1836: 533 × 0,760 = 404). La vx de la reacción en el suelo depende de la acción: 51 → −20, 52/53 → −25, el resto → −15. deck_vs_w llega a **1898**: el 5A de Reimu queda 11 pasos en la pose 3 sin golpear a Sanae (pendiente de vigilancia).
- reimu_cerca 1141 (sin resolver): el original no empuja en el 1141 (p1 1204,5 / p2 1235, con 8,5 de solape) y sí en el 1142. El motor empuja en el 1141 por la segunda pasada tras la pared (p2 estaba en 1240 al empezar el paso). No es por falta de caja: la pose 6 del 302 de Reimu y la 78 de Sanae la tienen.
- 825:3 de Sanae: víctima con cajas de defensa a medida en forma de cruz, alrededor de su posición: ±60×130, ±130×60 y ±110×110 (lista de víctimas +0x44 del gestor; wdeck_vs19). Si un ataque de Reimu las toca, Reimu se lleva el parón de atacante (f_0047ce20 → f_0047c990 → f_0047b660), sin daño. Esto no gasta el golpe contra Sanae.
- Guardia del rival fantasma (siguiente acción 150-159): el atacante gana la mitad del medidor (campo 11 / 2). La vx de la guardia la pone la acción: 151 → −10, 152 → −13.
- Bala 800 contra un rival en el aire: lanza con los campos 13/15/16 y el daño ×0,8 (deck_vs 2534).
- Emparejamiento de balas 800 del rival fantasma: velocidad igual y posición prevista (la anterior + la velocidad), porque dos balas con la misma velocidad se cruzaban (2535).
- **deck_vs_w coincide entero (2650 pasos)**, con todas las trazas de regresión iguales.

### Hechizo 607 en el motor (b607mid)
- Secuencia 1: se repite 102 pasos (n607 3153-3254) y después pasa a la 2.
- Anillos: desde el paso siguiente al inicio de la secuencia 1, uno cada 5 pasos, 15 en total, de 4 rayos 857 alrededor de (x + 18·dir, 120).
- Padres del anillo k:
  - salen a 8,5 + 12,75·k con ángulo 90·m − 25·k, y el paso en que nacen ya se han movido una vez;
  - frenan ×0,85 por paso durante 15 pasos; en el 15 la velocidad se limita a 2 como máximo, y después es fija.
- Rayo: va con su padre, con ángulo −(ángulo del padre) − 135.
  - Caja propia {0, −h, largo, h}: largo = r·√2 (r = distancia al centro: la cuerda hasta el padre vecino); h = min(20, 2·(edad − 13)); caja desde la edad 15.
  - Vive 105 pasos y golpea una vez, con los datos de la pose de la secuencia 3 del 857.
- Rot de cajas no cuadradas: el lado del largo y el del ancho, con los signos que cumplen P + R01 + R23 ≈ Q y producto cruzado positivo (−35° → [451,−316,22,32]; 235° → [32,−22,316,451]). La tabla por ramas de f_004643c0 solo estaba comprobada con cuadrados.
- Prueba contra el defensor: con dir −1 su caja de mundo sale con la y invertida, así que se ordena. Se usan las cajas de antes de los golpes del paso (4 rayos a la vez en 3202) y no se golpea si el defensor sigue en el parón de un paso anterior (3203-3212).
- n607 llega a **3268**: el muñeco recibe 200 sin que cambie ningún rayo (pendiente de vigilancia).
- Con el defensor en parón, los rayos prueban contra sus cajas de antes del golpe, porque el original no las recalcula. Esto sustituye a la regla de «no golpean en parón»: el 3268 golpea con el muñeco en parón.
- Corrección: las cajas del defensor se recalculan con su pose actual en cada paso, aunque esté en parón (w607d 3268: 71 seq 0). Se toman una vez por paso, antes del primer golpe.
- El "no golpe" del 3203 era 1 px de redondeo: la tabla de cosenos se generaba con el x87 en modo hacia arriba (cos 240° = −0,49999997) y el original usa −0,5. Ahora se genera con redondeo al más cercano, con deck_vs_w igual.
- n607 llega a **3289**; reimu_hechizos6 pasa de 2914 a 2951.
- 71: en el paso en que pasa a la seq 2 tampoco pierde vx contra la pared (n607 3289). n607 llega a **3290**: en el motor golpea un rayo a −65° que en el original no golpea.
- Rayos del 607: desde la edad 80 el largo deja de crecer (se queda el de la edad 79) y el rayo ya no golpea (194 = 0 sin golpe; w607e 3290: largo 1354). Con esto **n607 llega a 4498** y reimu_hechizos6 a 5811: el 607 coincide entero.
- 608: el espíritu sube 6 por paso desde los 84 pasos (n607 4498).
- Esfera 858 del 608 (provisional):
  - rebota en la pared (x > 1260 o < 20), invierte vx y puede volver a golpear (n607 4593);
  - en el vértice tras rebotar solo se para con 2 golpes, o si golpeó justo al rebotar;
  - n607 llega a **4607**: la esfera golpea por tercera vez 14 pasos después, sin rebotar. La regla "re-golpe a los 14 pasos" (NT_ORB14) rompe usocarta y hechizos3, así que falta la regla real (190/194/196 de la esfera).
- Esfera 858: 194 empieza en 2, así que golpea como mucho 2 veces (b608). El tercer golpe del 4607 es de otra esfera, que el motor mataba en el vértice por error (la condición de golpe al rebotar se cumplía también con 0 golpes). n607 llega a **4718**.
- Esfera 858 gastada (2 golpes o 2 rebotes en el suelo): se para al tocar el suelo y en el vértice; si no, sigue rebotando (n607 4614, 4630).
- La onda del 2B tampoco golpea a un rival agachado (3) pegado a la pared si tiene 10 pasos o más.
- **n607 coincide entero (5280 pasos)**, igual que b607 y b607x. Siguen: reimu_hechizos6 (5811), press_hechizos2, cardprobe, reimu_cerca, reimu_normales, reimu_505largo, w505corto, k505corto.
- 821, proyectiles de la 545 (hechizos6 5794-5840):
  - 6 al entrar en la seq 3, a 25 con ángulos −30 − 9·k, desde (x anterior, y + 96) + 3·v;
  - seq 0 en línea recta con la caja [8,−12,82,12] girada con la velocidad, y un golpe;
  - al tocar el suelo pasan a la seq 1 (vx × 0,25, vy 12,5, gravedad 0,25), sin golpe;
  - sin bonus de nivel (200).
- Reacción 51 desde la rama de golpe fuerte: vx −20.
- reimu_hechizos6 llega a **7532**.
- Orden en el original (wy_h6/wy_607): en cada paso las cajas se recalculan dentro de la prueba de golpes y la posición del personaje se escribe después (0046e049, desde f_004796c0); si hay golpe, no se mueve. En el motor, los objetos de P1 se prueban antes de actualizar a P2, así que la posición previa ya cuadra, pero la pose no. Para los rayos, si el lanzado (71/72/74) va a pasar de la seq 1 a la 2 (vy < 2), se usa ya la seq 2 (hechizos6 7532). reimu_hechizos6 llega a **7644**.
- La onda del 2B con 10 pasos o más tampoco golpea al rival que se levanta (199) en la pared. **reimu_hechizos6 coincide entero (8447 pasos).**
- Estrellas 850 del 600: las cajas del defensor se fijan una vez por paso, con el caso del despertar 199 pose 5 que usa la pose de la acción 3. Así dos estrellas golpean en el mismo paso (press_hechizos2 3974: 604). press_hechizos2 llega a **6255**.
- Espíritu durante los hechizos: el +6 por paso no empieza a un número fijo de pasos, sino en cuanto, desde la seq 1, se pulsa cualquier tecla (press_hechizos2 6270 a los 85; hechizos2 7431 a los 70, justo al pulsar abajo). Los arranques fijos (80/70/85/82/84) eran coincidencias de las trazas. **press_hechizos2 coincide entero (9202 pasos).**

### VS a dos jugadores (v11)
- Plataforma: `plat_pump2` entrega los botones de los dos jugadores.
  - Vita: P1 = puerto 0 o puerto 1; P2 = puerto 2 (`sceCtrlPeekBufferPositiveExt2`; PSTV o un plugin de mandos en la portátil).
  - PC: P1 con flechas, Z X C A, Q W; P2 con I K J L, U O P ;, 7 9 o con un mando SDL (con dos mandos, uno por jugador).
- `main.c`: modo VS por defecto, Reimu contra Reimu, sin rellenar la vida. `NT_PRACTICE=1` vuelve a la Práctica contra Sanae.
  - Flujo: ROUND n → FIGHT! → combate → K O / DRAW (150 pasos) → siguiente ronda; gana quien llega a 2 rondas. P1/P2 WINS y PRESS START para empezar otro combate.
  - Fuente de 5×7 hecha con rectángulos, solo para los textos del HUD.
- Comprobado en PC con una prueba sin ventana: los dos jugadores se golpean, con melé y con disparos.
- Pendiente: paleta alternativa en el espejo, Sanae controlable (el motor solo tiene el repertorio de Reimu), menú de selección, animación de KO y prueba con dos mandos reales.
- v12:
  - KO fuera de Práctica: el golpe que deja la vida a 0 siempre derriba (74), y el derribado se queda tumbado (98) sin levantarse (`Fighter.ko`).
  - Espejo: la Reimu del P2 carga con `palette001.pal` (`charview_load_pal`; caché aparte, unos 24 MB de GPU más).
  - Menú mínimo: VS 2P o PRACTICE, con arriba/abajo y A/START; SELECT vuelve al menú al acabar el combate (o en Práctica).
  - Las trazas de regresión siguen iguales.
- Pendiente: Sanae controlable. El motor solo modela el repertorio de Reimu; hay que modelar las acciones de Sanae con trazas suyas.
- Empuje en la pared (wcerca): el original empuja con las posiciones de antes de moverse (f_0047b840, antes del movimiento) y no vuelve a separar después. Las pasadas posteriores del motor no actúan si el que está contra la pared se acerca al otro más rápido de lo que el otro le empuja: los dos se mueven y quedan solapados un paso (cerca 1141: P2 a 5 frente al P1 a 3,5). **reimu_cerca coincide entera (1692 pasos).** Todas las trazas reproducibles de Reimu coinciden ya enteras.

### Sanae controlable (en curso)
- `sim.c`: `NT_P1CHAR=sanae` carga sanae.pat para el P1 y fija `Fighter.ch` = 1 (`battle_set_char`).
- `CharParams` por personaje, medidos con las trazas sanae_*:
  - andar: 6 hacia delante y 5 hacia atrás;
  - salto: vy 14, gravedad 0,5, vx 5;
  - dash: 10 fijo; al soltar (204), frena 0,5 por paso.
- Primer paso distinto: sanae_basico 850, sanae_dash 298, sanae_normales 285, sanae_skills 368, sanae_hechizos 215. Las trazas de Reimu siguen iguales.
- Sanae (v13):
  - impulsos de sus normales (301 vx 10/−1,5; 302 10/−1,25; 303 7,5/−0,75; 304 12/−0,6, deslizándose y levantándose al acabar la seq 0);
  - 66A con la velocidad de su dash;
  - modo genérico provisional para sus acciones 400-699: secuencias del PAT en orden, una secuencia en bucle que da la vuelta pasa a la siguiente o termina, golpea con las cajas de sus poses, sin proyectiles.
- Selección en `main.c`: menú → SELECT (cada jugador elige REIMU/SANAE con izquierda/derecha y confirma con A; B vuelve). Gráficos por personaje y paleta cargados bajo demanda (`charview_free`); acciones de combate < 700 y 800-899.
  - Reimu 32 MB y Sanae 24 MB de atlas.
  - vitaGL con 40 MB de RAM para texturas, además de los 64 MB de CDRAM.
- Primer paso distinto en las trazas de Sanae: basico 1337 (5B), dash 298, normales 593 (2B), skills 368, hechizos 215. Las de Reimu siguen iguales.
- Sanae, más:
  - 5B (400) y 2B (402): balas 800 en elipse, una por paso; al entrar en la seq 3 salen a 15 y se pagan 200 de espíritu y 30 de medidor.
    - 5B: 8 balas, centro (x − 200·dir, 110), semiejes 50 × 100, ángulo −4°·sen θ.
    - 2B: 10 balas, centro (x, 20), semiejes 150 × 25, hacia arriba con 6°·cos θ.
  - 5C (410): bola 805 a 20 que frena ×0,92; golpea una vez antes de la edad 30; a la edad 30 suelta la cabeza rápida (seq 4: +1,5 por paso, 4 golpes, 3 pasos quieta tras cada uno). La prueba usa la posición de antes de moverse.
  - Costes en el modo genérico: B al entrar en la seq 3; C y habilidades en la primera pose sin el bit 0x40 (200 de espíritu; +30 B, +50 C y habilidad). Sin el botón mantenido, la seq 1 (carga) se salta (B) o la acción termina (C).
  - Habilidades: 236 → 500, 623 → 540, 214 → 560 (421 → 520 sin medir); 214C sale como 5C.
  - Dash: 8 pasos como mínimo; el paso en que acaba la frenada aún avanza. Dash atrás: −10, vy 4, gravedad 0,4, frenada 2.
- **sanae_basico (1548) y sanae_dash (1417) coinciden enteras.** sanae_normales 603, sanae_skills 1007, sanae_hechizos 4091. Reimu sigue igual.
- Costes de los hechizos de Sanae (data/csv/sanae/spellcard.csv): 200: 2, 201: 2, 202: 4, 203: 2, 204: 3, 205: 5, 206: 3, 207: 4, 210: 5. La regla genérica de costes ya no cobra en las acciones 600-699. sanae_hechizos llega a **4227**, donde el hechizo 603 deja caer objetos 853 (pendiente de modelo).
- Compilación de la Vita: con `-O2` `vita-elf-create` se cuelga (0xC0000374) al leer las reubicaciones; `build.py` usa `-O3` para la Vita. v14 enviado.
- Bola 805 de Sanae (wsk 1007):
  - la cabeza lenta no se mueve el paso en que nace y golpea con su posición ya movida;
  - la rápida nace a los 30 pasos (edad 31), en la posición de antes de moverse de la lenta, y lleva una caja propia que crece: ±(33 + edad) × ±(78 + 2·edad).
- Los objetos de Sanae prueban contra la pose del defensor con la predicción de la seq 2 de los lanzados (`obj_target_pose`, la misma de los rayos del 607).
- 623B de Sanae (540): vx 12,5 y coste en la pose 7; la seq 1 dura 20 pasos; en la seq 2, mitad de velocidad y −0,5 por paso.
- En Sanae, 421 no da habilidad (sale 5B) y 214C tampoco (sale 5C).
- sanae_skills llega a **1967** (física de una acción aérea). sanae_basico y sanae_dash coinciden enteras; Reimu sigue igual.
- 623 aéreo de Sanae (542, sanae_skills 2767-2847): flota con su vy hasta la pose 7 de la seq 0, donde sale en horizontal a 12,5 y paga (200 de espíritu, +50 de medidor); la seq 1 dura 20 pasos quieta en altura; en la seq 2 vx −0,25 y vy −0,5 por paso; la seq 3 sigue cayendo; el paso en que toca el suelo pasa a la seq 4 con vy 0, que frena 0,5 por paso. **sanae_skills coincide entera (3489).**
- Normales de Sanae (sanae_normales):
  - balas 800: el original las prueba contra el rival ya movido en ese paso y, si golpean, deshace el movimiento (se predice con una copia del luchador; 603);
  - 2B sin abajo acaba en 3 (levantarse);
  - 6B (401): 8 balas en la elipse 50 × 100 de centro (x, 350), cada una girada con su ángulo de salida φ = −45° − 4°·sen θ, y salen a 15 con ese ángulo;
  - 2C (412): no se corta al soltar C; la seq 1 dura 11 pasos; en la pose sin 0x40 salen cinco 806 desde (x, 400) a 10, en abanico −50°…−130°. Caja a medida ±(36 + techo(2·edad/3)); no golpea con el parón del rival > 3; tras golpear se queda quieta mientras dura el parón; a los 6 pasos del golpe, o al bajar de y = −20, se apaga (×0,75 por paso, 24 pasos). Acaba en 3;
  - 6C (411, adelante + C): paga al entrar en la pose 1 de la seq 0; en la pose 2 nace el torbellino 807 en (x − 20·dir, 120): 12 pasos quieto, luego sale a 35 frenando 1,5 por paso y golpea una vez con la caja de su pose 1 (±90 × ±96); con 0,5 retrocede acelerando 0,1; dura 62 pasos. En Práctica el espíritu vuelve a subir +6 por paso a los 61 pasos del gasto;
  - j2A (308): al conectar pasa, tras el parón, a la seq 2 quieta; en su pose 2 rebota con vx 6, vy 10 y gravedad 0,5; acaba en caída;
  - j8A (309): impulso en la pose 4: vx 2, vy 15, gravedad 0,85 (el de Reimu queda solo para Reimu);
  - j5C (414): la bola 805 sale desde (x + 85·dir, y + 112).
- **sanae_normales coincide entera (2322).** Reimu sigue igual (deck_vs_w, n607, hechizos6, press_hechizos2, cerca).
- Hechizo 603 de Sanae (sanae_hechizos 4140-4260), medido pero sin modelo completo:
  - cuatro objetos 853 (seq 0, caja ±20) cada 8 pasos desde la pose 5, nacen en (x + 15·dir, 215) con vy 17 y gravedad 0,5; vx aleatoria (2,1; 2,2; 5,5; 6,2 en la traza: no basta para fijar la fórmula del MT);
  - al tocar el suelo explotan: el 1.º en la seq 6 (sin golpe), el 2.º y el 4.º en la seq 16 (±180, cruz ±125 × ±210); el 3.º golpea al rival en el aire y explota en la seq 7. Cajas: seq 5 ±92, seq 7 ±80 × ±55, seq 8 ±120, seq 14 ±37 (cascotes), seq 16 ±180.
- Hechizo 603 con la traza sanae_603 (4 usos con el muñeco lejos):
  - vx de los 853 entre 2,1 y 7,9 → modelo 2 + rand(60)/10;
  - la explosión al caer es al azar: seq 5 (×5), 6 (×3, sin golpe), 7 (×1), 16 (×7). Duran 6: 30, 16: 38, 5: 83 y 7: 87 pasos. En el motor golpean una vez en sus 10 primeros pasos; si el objeto toca al rival explota en la 7;
  - `battle_rand_hook`: el simulador da estos aleatorios desde la traza (el original los saca del MT global, que también gastan los efectos); en el juego salen del RNG.
  - Sin modelar: los cascotes (seq 14, ±37, velocidades al azar) que golpean en sanae_hechizos 4230.
- Otras cosas medidas en sanae_603:
  - 5AAA de Sanae (321): vx 10 en la pose 4, frena 0,5. 5AAAA (322): vx 25 en la pose 4, frena 1,5. 5AA (320) sin impulso;
  - la regla de retroceso contra la pared también vale para la 51 cuando golpea Sanae;
  - lanzado contra la pared a 30 (5AAAA): reacción 76 en vez de 78. Quieto 7 pasos, luego se da la vuelta y sale con vx −3, vy 10 y gravedad 0,5. Los golpes siguientes van ×0,8, y un golpe en el 76 usa la reacción aérea del campo 13 mirando de nuevo al atacante;
  - Sanae al acabar un normal con A recién pulsado: 5A en el mismo paso.
- Estado: sanae_basico, dash, skills y normales coinciden enteras; sanae_hechizos llega a 4230 (cascotes) y sanae_603 a 447 (un retroceso de 2 px de Sanae cuando el rival lanzado (71) llega a la pared, sin explicar). Reimu sigue igual.
- **sanae_603 coincide entera (31673).** Lo nuevo:
  - el campo 4 del bloque de impacto es el untech: con los golpes de Sanae, el lanzado que lo agota ya no recibe golpes cuerpo a cuerpo (467);
  - el atacante retrocede 2 una vez cuando el 71 lanzado por un golpe suyo cuerpo a cuerpo empuja la pared (447);
  - cascotes 14 de la explosión 6: tres a 6, separados 120° desde un ángulo al azar; giran 1° por paso hacia (rival.x, rival.y + 100) hasta alinearse; caja ±37; mueren al golpear o bajo y = −250. Prueban contra la pose predicha del lanzado (`obj_target_pose`);
  - los golpes de los objetos 853 marcan el combo (×0,8 los siguientes, como la bola 805);
  - hitsAll (0x100000 en los flags de ataque): las explosiones 5, 7, 8 y 16 del 603 golpean también a Sanae salvo que roce (0x400) o sea invulnerable a proyectiles (0x4000). La golpeada no se mueve ese paso y su golpe no lleva el factor de vida. La 5 repite cada 7 pasos hasta la edad 77; la 16 solo los 4 primeros pasos;
  - lo que gana el que recibe (daño/20) no lo frena el bloqueo de después del hechizo;
  - en Práctica, al levantarse (3) el espíritu vuelve a 1000;
  - 520 (421 por carta): paga en la pose 5 y lanza una rana 815 desde (x − 35·dir, 196) con v (4, 17) y gravedad 0,5; al caer explota en la seq 7 (y −1,5, sin hitsAll, 67 pasos);
  - con el mazo vacío el medidor sigue subiendo; al llegar a 500 el robo falla y vuelve a 0.
- sanae_hechizos sigue en 4230: el muñeco (77, seq 0) recibe 71 de daño con vy 10 y ningún objeto que yo vea lo toca. Pendiente de un volcado.
- sanae_hechizos 4230 resuelto con volcados (wsh, wsh2, wsh3). El muñeco de estas trazas es Sanae. En la 77 da vueltas: +0x12c baja 30° por paso (en la prueba de objetos del rival ya va un paso adelantado: −60, −90…). Sus cajas de cuerpo (las del PAT reflejadas con dir) giran spin·dir alrededor de (x, y + 86) y se prueban por separación de ejes (`spun_overlap`). El golpe borra el giro. La rana prueba con la posición del muñeco sin mover. Con la 77, la reacción es la aérea del campo 13. La rana que toca explota en la 7 al paso siguiente, ya movida. sanae_hechizos llega a **4281** (cascote contra el muñeco en la seq 1 de la 77, pendiente).
- Con wsh4/wsh5: en la 77 el giro sigue acumulándose también en la seq 1 (−30 por paso, se usa módulo 360). La separación de ejes es estricta (tocarse no cuenta). La caja del cascote usa y truncada. Los cascotes viven 240 pasos como mucho. **sanae_hechizos coincide entera (6513).** Con eso todas las trazas de Sanae (basico, dash, skills, normales, hechizos, 603) y las de Reimu coinciden.
- Cartas alternativas (en curso, sanae_alt104-110):
  - tabla de costes por acción: pagan al entrar en una seq/pose fija (500/501 y 525/530/545/547/565/570 en 0:4, 505/506 en 2:0, 510-513 en 1:0, 543 en 0:9, 550-553 en 0:1, 415 en 0:1). En Práctica regeneran +6 a los 60 pasos;
  - 565 (carta 107): objeto 826 desde (x + 100·dir, 0). Quieto 9 pasos, a 10 durante 6, luego frena 0,75 hasta 1 y golpea al empezar cada vuelta de 8 pasos, con la caja de su seq 2 pose 0. Sus golpes no marcan el ×0,8;
  - la reacción 57 por la rama de nivel 3 sale con vx −15 (no −25);
  - j6C de Sanae = 415: entra como j5C (×0,2), gravedad 0,05 hasta el 2.º paso de la pose 4 de la seq 2, luego 0,5; no se corta al soltar C.
- sanae_alt104 llega a 1678: la misma entrada (236C en el aire) da 415 la primera vez del ciclo y 414 la segunda. Pendiente de saber qué lo decide.
- Kanako (w104k2): la 415 (j6C) pone +0x89c = 210 al pagar; se mantiene mientras dura la 415 y después baja 1 por paso. Con +0x89c > 0, adelante + C en el aire da 414 (j5C) en vez de 415.
- Ranuras con carta alternativa: el comando de Sanae da base + 5·variante (+1 con C) en el suelo y +2/+3 en el aire, si la acción existe. Las bases son 236 → 500, 421 → 520, 623 → 540 y 214 → 560; la variante 1 viene de las cartas 104-107 y la 2 de las 108-111. 510-513: la seq 1 dura 10 pasos. Con una seq en bucle, el coste solo se paga al entrar desde otra seq.
- Giro dibujado: `charview_draw_rot` gira el sprite spin·dir alrededor de (x, y + 86), lo mismo que las cajas (v19).
- sanae_alt104 llega a 3038: faltan los objetos 812 de la 510 (círculos que lanzan proyectiles desde x ± 145, y 380).
- Graze (gz_marisa1/2, gz_yuyuko): si la pose del que recibe tiene el flag 0x400 y el ataque del objeto es rozable (0x400000), la bala no golpea y sigue viva. El roce no cambia espíritu ni medidor. `obj_grazed` está en todas las pruebas de objetos. En `main.c`, el SE 037 suena al empezar el roce y se dibuja un destello provisional (el efecto original está sin medir). La destrucción por densidad (grazeCounter ≥ densidad) no está modelada: en los replays no ocurre. Todas las trazas siguen iguales (v20).
- Rendimiento (v21, reglas del usuario):
  - CPU a 500 MHz (exige el overclock del usuario; si no, vuelve a 444);
  - DMR: `sceAppMgrGrowMemory` pide +125 MiB (381 en total), bajando de 5 en 5 si falla;
  - CapUnlocker: se prueba un hilo con afinidad al 4.º núcleo;
  - cada segundo, el log da una línea con etiqueta [OK]/[CPU-bound]/[GPU-bound] (simulación, dibujo, swap) y otra con el reloj real, lo que dio DMR, los núcleos y la memoria libre. Si DMR no da los 381 MiB, [RAM-bound].
  - Nada verificado aún en hardware.
- Primera prueba en hardware (v22, agente de la sesión padre):
  - arranca; DMR da +125 MiB (381 en total) y el 4.º núcleo está disponible;
  - 60 FPS en 805 de 809 segundos (simulación ≤ 0,66 ms, dibujo ≤ 0,64 ms, swap 15-19 ms);
  - CPU por núcleo 2,5 / 5,6 / 4,4 / 11,2 %;
  - el reloj se queda en 444 MHz aunque se piden 500 (lo limita PSVshell o el firmware);
  - la carga de los gráficos de Reimu tarda unos 9-10 s.
  - v21 se caía por un snprintf con los argumentos desordenados en plat_info (corregido; la Vita compila con -Werror=format).
- v23:
  - sceKernelPowerTick (sin suspensión automática ni apagado de pantalla) en cada fotograma y en un hilo cada segundo, también durante las cargas;
  - callback de energía que registra suspensión, reanudación y apagado;
  - "salida: <motivo>" en cada camino de salida;
  - un intervalo > 1 s se etiqueta [SUSPENDIDO].
