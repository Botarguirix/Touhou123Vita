# Hito: Touhou 12.3 nativo en PS Vita (reimplementación)

Escrito el 11 de noviembre de 2026. Sustituye como objetivo principal a la recompilación estática ([ROADMAP_RECOMP.md](ROADMAP_RECOMP.md)), que pasa a ser **referencia y banco de pruebas**.

## 1. Por qué

La recompilación (v13–v29) ejecuta el código original traducido: la lógica corre a 60 pasos por segundo en la Vita, pero el juego decide cómo dibujar (un `DrawPrimitiveUP` por sprite, texturas de 32 bits, cargas a su ritmo) y solo podemos adaptarnos por debajo. Medido en la v25: combate a ~572 de 600 fotogramas por 10 s; cada mejora siguiente rompió la carga o no cambió nada. Para controlar dibujo, memoria y carga hay que escribir el juego.

## 2. Decisiones (11 nov 2026)

| Tema | Decisión |
|---|---|
| Enfoque | **Reimplementación nativa en C** para la Vita, escrita a mano. La lógica se recupera función a función con Ghidra, la recomp y trazas, pero se reescribe, no se copia. |
| Versión | **1.10a** (SHA-256 `f0db9366…`). |
| Alcance inicial | **Todos los modos sin red**: historia, arcade, VS CPU, VS 2P local, práctica, replays locales, perfiles y mazos. La red (y la compatibilidad de netplay con PC) queda para después, módulo a módulo. |
| Datos | Los DAT del usuario (`th123a/b/c.dat`, `th105a/b.dat`, `th123e.dat` opcional), leídos en tiempo de ejecución. Nada comercial en git. |
| Fidelidad | La lógica de combate debe ser **determinista y fiel**: el mismo replay produce el mismo combate. Se comprueba contra la recomp (sección 5). |

## 3. Qué tenemos para empezar

- **`legacy/`** (congelado, ~4 900 líneas C): lectores de DAT, CV2, PAL y PAT v5 validados contra Shady Packer (Reimu 4 436 poses y Cirno 3 429 sin diferencias; sprites idénticos píxel a píxel), auditoría de 12 189 imágenes de 20 personajes, y una demo Reimu/Cirno con poses, caminar, saltos y la cadena 5A→5AAAA. Ver [DATA.md](DATA.md), [PAT_COVERAGE.md](PAT_COVERAGE.md).
- **La recomp** (`recomp/`): el juego completo funcionando en PC y Vita. Sirve como oráculo: se puede trazar cualquier variable del juego original en cualquier fotograma.
- **Inventario del PE** ([PE_INVENTORY.md](PE_INVENTORY.md)): 6 406 funciones descubiertas, el código de personajes en `0x490000`–`0x800000`, switch y vtables resueltos.
- **Lo aprendido en la Vita**: el trace en hilo aparte, texturas DXT5 comprimidas fuera del hilo principal, presupuesto de GPU, audio con `sceAudioOut` sin bloqueo, vorbis nativo, fuentes y teclado.

## 4. Arquitectura del motor nuevo (`native/`)

| Capa | Contenido | Nota Vita |
|---|---|---|
| Plataforma | ventana/pantalla, input, audio, archivos, tiempo, hilos | vitaGL o GXM directo, `sceCtrl`, `sceAudioOut` |
| Recursos | DAT, CV2, PAL, PAT, CSV/TXT de datos, BGM ogg, SE wav | se parte del código de `legacy/` |
| Render | lotes de sprites (miles por fotograma en una sola llamada), atlas, texturas en formato de GPU preparadas al cargar | objetivo: 1–2 ms de dibujo por fotograma |
| Simulación | bucle fijo de 60 Hz, entrada → personajes → objetos → colisiones → cámara/HUD | determinista, sin depender del render |
| Juego | escenas (título, menús, selección, mazo, combate, historia, resultados), guardado | |
| Personajes | máquina de estados por personaje, cartas (habilidades, hechizos, sistema), clima | es la mayor parte del trabajo |

## 5. Cómo se comprueba la fidelidad

1. **Trazas de estado desde la recomp**: la recomp escribe por fotograma posición, velocidad, acción, pose, HP, espíritu, cartas y clima de ambos personajes mientras reproduce un replay (`.rep`).
2. **El motor nativo reproduce el mismo replay** y escribe la misma traza.
3. Una herramienta compara ambas y marca el **primer fotograma que difiere** y qué campo. Así cada acción de cada personaje se verifica sin juzgar a ojo.
4. Una batería de replays por personaje (los que el usuario graba en PC o en la Vita con la recomp) va creciendo con cada movimiento implementado.

## 6. Fases

| Fase | Entregable | Cómo se sabe que está hecha |
|---|---|---|
| **0. Base** | `native/` con build PC + Vita, capa de plataforma, recursos (desde `legacy/`), render por lotes, audio, log | arranca en la Vita y muestra un escenario y un sprite a 60 FPS |
| **1. Oráculo** | trazas de estado por fotograma en la recomp + herramienta de comparación + formato de replay | la recomp exporta la traza de un replay completo |
| **2. Núcleo de combate** | bucle de 60 Hz, física, colisiones, daño, guardia, espíritu, HUD, cámara, escenario, con **un personaje** (Reimu) contra un muñeco | replays de Reimu idénticos a la recomp en movimiento, normales y daño |
| **3. Sistema completo con 2 personajes** | especiales, hechizos, cartas de sistema, clima, IA básica | replay Reimu vs Marisa idéntico de principio a fin |
| **4. Plantel 12.3** | los 20 personajes, uno a uno | cada uno con su batería de replays verde |
| **5. Modos** | título, menús, selección, editor de mazos, VS CPU, VS 2P, práctica, replays, perfiles | se juega de principio a fin sin la recomp |
| **6. Historia y arcade** | escenas de diálogo, guion de historia de cada personaje, arcade | historias completables |
| **7. Pulido Vita** | 60 FPS estables, tiempos de carga, memoria, controles táctiles opcionales | 60/60 en combate durante 10 min |
| **8. Red** (después) | adhoc/Wi-Fi, y si se decide, compatibilidad con PC | fuera del alcance inicial |

## 7. Tamaño real

Es un proyecto largo: un juego de lucha completo con 20 personajes y cientos de acciones y cartas cada uno. Orden de magnitud: la fase 0 y la 1 se pueden tener en pocas sesiones; la 2 y la 3 son el núcleo difícil; la 4 es la más larga (cada personaje es un proyecto en sí). Avanzar por fases con pruebas automáticas evita reescribir.

## 8. Reglas

Las de [AGENTS.md](../AGENTS.md): nada comercial en git (ni el `.exe`, ni DAT, ni recursos extraídos, ni C generado, ni desensamblado completo), documentación en español, no inventar resultados. El código de `native/` es propio: se escribe entendiendo el comportamiento, no transcribiendo la salida del descompilador.
