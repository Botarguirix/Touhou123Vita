# Roadmap de Reimu Hakurei (nativo)

Estado a 12 de noviembre de 2026 (actualizado tras las trazas con mazo propio). Plantilla para los demás personajes: cada uno tendrá su `NATIVE_ROADMAP_<nombre>.md` con la misma estructura. El `reimu.pat` del juego tiene 1008 movimientos en unos 230 números de acción y 834 imágenes.

Leyenda: ✅ comprobado idéntico al original (traza indicada) · 🟡 hecho con supuestos o en parte · ⬜ sin hacer.

## Método (igual para cada ítem)

1. Grabar un guion en Práctica con `native/tools/oracle_record.py` (queda la traza del original con la mano y el medidor).
2. Comparar con `native/tools/simcheck.sh` (marca el primer paso distinto y la columna).
3. Corregir el motor hasta que la traza sea idéntica; anotarlo en `NATIVE_F2.md`.
4. Antes de medir, mirar los nombres de campos y flags de la pose (SokuLib) y las tablas de la wiki.

## 1. Movimiento

| Ítem | Estado | Traza |
|---|---|---|
| Quieta, agacharse, levantarse, andar | ✅ | practice_basico, reimu_cerca |
| Saltos (arriba, adelante, atrás), aterrizaje | ✅ | practice_check |
| Saltos altos (208/209), vuelo (214) | ✅ | reimu_basico |
| Dash adelante y atrás, dash aéreo | ✅ | reimu_dash |
| Guardia en pie y agachada, guardia aérea | ⬜ | necesita un rival que ataque |
| Graze (flag 0x400 de la pose) | ⬜ | necesita proyectiles del rival |
| Dash cancelable al golpear, cancel de vuelo | 🟡 | revisar |

## 2. Normales

| Ítem | Estado | Traza |
|---|---|---|
| 5A, 5AA, 5AAA, 5AAAA, 2A, 6A, 3A | ✅ | reimu_umbral5a, reimu_normales |
| 5B, 6B, 2B, 2C, 5C | ✅ | reimu_basico_objs, reimu_normales |
| Aéreas j5A, j2A, j6A, j8A, j5B, j5C | ✅ | reimu_normales |
| Agarre (flag de agarre) | ⬜ | |
| D (cambiar de dirección / ataque especial) | 🟡 | reimu_d |
| Variantes por distancia (5A cerca y lejos) | 🟡 | umbral exacto sin medir |

## 3. Habilidades (cartas 100 a 111)

| Ítem | Estado | Traza |
|---|---|---|
| 236B/C suelo (card 100 → 500) | ✅ | reimu_236, reimu_hechizos |
| 236B/C aire (502/503) con amuletos | ✅ | reimu_236, reimu_skills |
| 214B/C (esfera 815) suelo y aire | ✅ | reimu_skills |
| 421B/C suelo y aire | ✅ | reimu_skills, reimu_hechizos2 |
| 623B/C suelo (560/561) | ✅ | reimu_skills |
| Versión con carta: ×1,1 de daño y cancelación | ✅ | reimu_hechizos |
| Cartas 104 a 111 (versiones alternativas de las cuatro habilidades) | ⬜ | hace falta que salgan en el mazo (acciones 505 a 513, 525 a 531, 542 a 546, 550 a 551, 565 a 573) |
| Entradas con búfer y ventana de 15 pasos | ✅ | skills |

## 4. Hechizos (cartas 200 a 219)

| Carta | Acción | Coste | Estado | Traza |
|---|---|---|---|---|
| 208 (orbes) | 608 | 1 | ✅ | reimu_usocarta |
| 200 (abanico de 10 disparos) | 600 | 2 | ✅ | reimu_usocarta, reimu_hechizos, reimu_hechizos2 |
| 201 (orbes en anillo) | 601 | 5 | ✅ | reimu_hechizos2 y hechizos3 completas |
| 209 (esfera grande) | 609 | 2 | ✅ | reimu_hechizos4 |
| 204 (columna) | 604 | 2 | 🟡 | línea de tiempo y objeto igual en reimu_hechizos4; golpes sin comprobar |
| 214 (saltos y patada) | 614 | 3 | ✅ | reimu_hechizos5 completa (dos veces) |
| 207 (coste 3) | 607 | 3 | ⬜ | grabación reimu_hechizos6 en curso |
| 206 (columna alta) | 606 | 4 | 🟡 | línea de tiempo igual; golpes sin comprobar |
| 210 (campo, sin daño) | 610 | 4 | ✅ | reimu_hechizos5 |
| 219 (siete sellos) | 619 | 5 | 🟡 | línea de tiempo igual en reimu_hechizos5; órbita de los sellos aproximada; golpes sin comprobar |
| Parón de tiempo al declarar, bloqueo del medidor (mientras dura el hechizo y 120 pasos más) | ✅ | hechizos, hechizos2, hechizos4 |
| Variante aérea de los hechizos "Air OK" | ⬜ | |

Los costes salen de `data/csv/reimu/spellcard.cv1` (descifrado con la clave de NATIVE_F2). Cualquier mazo se puede imponer con `oracle_record.py --deck` (máximo 4 copias de cada carta; el juego descarta el mazo si no) y cada grabación larga tarda unos 10 minutos.

## 5. Cartas de sistema

| Ítem | Estado | Traza |
|---|---|---|
| Carta 1: animación 694, espíritu +10 por paso durante unos 400 pasos | 🟡 | reimu_hechizos y hechizos2 (la duración es un supuesto dentro de 335 y 465) |
| Resto de cartas de sistema (otros ids de la lista) | ⬜ | |
| Robo de cartas, mazo barajado con la semilla del replay, cambio de carta, medidor por golpear, disparar, recibir | ✅ | normales_cards, hechizos |

## 6. Objetos y proyectiles

| Objeto | Estado |
|---|---|
| 800, 801, 807, 808, 810, 815 (amuletos, teledirigido, onda, pilar, amuletos de 236, esfera 214) | ✅ |
| 850 (hechizo 200) y 858 (hechizo 208) | ✅ |
| 853 (hechizo 201) | 🟡 posiciones al 0,02 px, golpes con un fallo |
| 890 y 891 (anclas y explosiones del 201) | ⬜ solo visuales, sin caja de ataque |
| Resto de objetos del PAT (820 a 827, 848 y siguientes) | ⬜ |

## 7. Reacciones al recibir golpes

| Ítem | Estado |
|---|---|
| 50, 51, 52, 57, 58 (golpes), 71, 72, 74, 77, 78 (lanzamientos y rebote), 97, 98, 199 (caída y despertar) | ✅ |
| 53, 56, 70, 73, 76 y las de guardia (40 a 47) | ⬜ |
| Quedarse en el aire, techo, rebote en el suelo con distintas velocidades | 🟡 |
| Combo: proración, tope, daño por vida, bits de reducción | 🟡 (bits de flags sin todos verificados) |
| Recibir golpes de otro personaje real (no solo de un muñeco) | ⬜ |

## 8. Fin de ronda, vida y espíritu

| Ítem | Estado |
|---|---|
| Espíritu: consumo por habilidades, regeneración en Práctica | ✅ |
| Espíritu real (recuperación, rotura de espíritu) | ⬜ |
| Vida a 0, KO, fin de ronda, repetición de ronda con nuevo barajado | ⬜ |
| Clima y arma del personaje | ⬜ |

## 9. Presentación de Reimu

| Ítem | Estado |
|---|---|
| Poses y escala (×2) con anclas, caché de carga | ✅ |
| Todas las poses por acción en la demo (lista de acciones cargada a medida) | 🟡 |
| Efectos de hechizo (explosiones 891, estelas, fondo de hechizo) | ⬜ |
| Sonidos por acción (se, voces) | 🟡 solo algunos |
| Retrato y HUD real | ⬜ |

## 10. Criterios para dar a Reimu por terminada

- Todas las trazas de la batería (hoy 14) idénticas, incluidas las de cada hechizo y de cada habilidad alternativa.
- Una traza contra un rival real (otro personaje o rival reproducido) en la que Reimu guarde, roce proyectiles y reciba combos, idéntica a la original.
- Ronda completa: inicio, KO, fin, repetición, con la baraja correcta en cada ronda.
- Demo en la Vita a 60 FPS con todo lo anterior y el HUD real.

## 11. Próximos pasos de Reimu, en orden

1. Hechizo 207 y habilidades alternativas (reimu_hechizos6 en curso); golpes de 204, 206 y 219 con el rival al lado.
2. Cartas de habilidad alternativas (104 a 111) con `--deck`.
3. Hechizos en el aire.
4. Guardia y graze con los flags de las poses (cuando haya un rival que ataque).
5. Guardia y graze (grabación `reimu_guardia` preparada), `deck_vs` completo con el rival fantasma, el paso 1141 de `reimu_cerca`.
6. Fin de ronda y vida real; clima.
7. HUD real y efectos.
