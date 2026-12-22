# Análisis del parche inglés th123e v1.1a (tarea T15)

Rehecho el 21 de diciembre de 2026. El análisis original se perdió con el disco. Este documento solo recoge nombres, direcciones, conteos y conclusiones; no incluye ni el DAT, ni el DLL, ni nada extraído de ellos, ni el texto de la traducción.

## Estado (21 de diciembre de 2026)

- **Fase 1** (recursos de `th123e.dat`), **fase 2** (las tres TTF; `th123e.c`, `glyph.c`) y **fase 3a** (código del parche; v33) están hechas y comprobadas en la Vita.
- Para la fase 3a, los parches no se leen de forma estática: `tools/th123e_lift_table.py` **emula con Unicorn** el instalador del DLL, porque tiene bucles que rellenan con NOP y ramas según la configuración. Salen 214 escrituras reales, frente a las 137 de `tools/th123e_patches.py`, que solo ve la primera vuelta de cada bucle. La tabla resultante (124 regiones para el lifter y 16 omitidas) se queda en `artifacts/`.
- El lifter genera, en cada región, la versión parcheada y la original (`t123e_on`). El host copia la imagen del DLL como datos e implementa sus seis ganchos de fuente.
- **Fase 3b (v34), hecha:** el ancho proporcional (0x436750), el separador `\,` de los CSV (0x82112A), los escapes `\' \" \\ \,` del texto (0x6578131A), el espaciado mínimo (0x657813F6), las etiquetas `<…>` antes de `sprintf` (0x657820F8) y el ajuste de posición (0x657812F4). Comprobado en la Vita: las descripciones de cartas con comas ya no se cortan. Ya no se omite nada, salvo lo que resuelve el host y el NOP mal puesto.
- La emulación confirma el error de 0x412130: el parche escribe ahí el NOP. No se reproduce.

## Archivos analizados

| Archivo | Tamaño | SHA-256 |
|---|---|---|
| `th123e.exe` (lanzador) | 8 192 | `5305b9ee…283494` |
| `th123e.dll` (parche) | 243 200 | `bb289d75…f3dc` |
| `th123e.dat` (recursos) | 2 073 690 | `0c52ab48…4c78c50` |
| `th123.exe` 1.10a (destino) | 4 816 896 | `f0db9366…a16731e` |

Se copian a `artifacts/th123e/`, que está ignorado por git. Las herramientas lo regeneran todo:

```
python tools/th123e_dat.py artifacts/th123e/th123e.dat --json artifacts/th123e/index.json
python tools/th123e_patches.py artifacts/th123e/th123e.dll original/th123.exe      # patches.tsv, strings.tsv
python -m unittest tests.test_th123e_dat -v
```

## Cómo actúa el parche en Windows

1. **`th123e.exe`** arranca `th123.exe` suspendido (`CreateProcessW`), reserva memoria en el proceso (`VirtualAllocEx`, `WriteProcessMemory`), carga `th123e.dll` con `CreateRemoteThread` y reanuda el hilo.
2. **`DllMain`** del DLL (VA 0x65781686, base 0x65780000; MinGW, C++ con zlib 1.2.3, minizip 1.01 y libpng 1.2.15beta5 enlazados) escribe 105 parches sobre la imagen del juego con cinco ayudantes que llaman a `VirtualProtect` y `memcpy`:

   | Ayudante | Escribe |
   |---|---|
   | 0x657815F0 | N bytes (copia) |
   | 0x65781620 | un desplazamiento rel32 (destino − (dirección + 4)), para `call`/`jmp` |
   | 0x6578163E, 0x65781656 | un dword |
   | 0x6578166E | un byte |

   Antes registra las tres fuentes TTF del DAT con `AddFontMemResourceEx`.
3. **Los ganchos** a los que saltan esos parches vuelven a usar los ayudantes en tiempo de ejecución (32 escrituras más) para cambiar de fuente y de tamaño de letra justo antes de ciertos dibujos y restaurarlos después.

En una recompilación estática nada de esto funciona: el código del juego ya está traducido a C y sus inmediatos están fijados en el C generado. Escribir en la imagen del exe no cambia lo que se ejecuta.

## `th123e.dat`

Es un **ZIP normal** (deflate o almacenado, sin contraseña ni comentario) con 429 entradas. El nombre es la ruta del recurso, en minúsculas y con `/` cambiado por `_`; las imágenes van en PNG con el nombre `.png` donde el juego pide `.cv2`.

| Tipo | Entradas | Bytes | Qué es |
|---|---:|---:|---|
| `png` | 333 | 1 789 832 | imágenes con texto: menús, nombres de clima, guía, títulos de etapa, créditos, selección de personaje… |
| `cv0` | 38 | 235 540 | guiones de historia (Sanae, Cirno y Meiling) y diálogos de victoria de los 20 personajes |
| `cv1` | 35 | 135 709 | CSV de nombres de cartas (`*_spellcard`, `*_storyspell`), música y cielo |
| `dat` | 19 | 8 363 | disposición de menús |
| `pat` | 1 | 31 994 | `data/infoeffect/effect.pat` |
| `ttf` | 3 | 157 124 | fuentes: MonoSpatialModSWR, WinterthurCondensed y Bitstream Vera Sans Mono |

Los **426 recursos** que no son fuentes son justo los que ya sirve `recomp/host/th123e.c` (fase 1) desde su caché. Las tres TTF no son recursos del juego: el DLL las registra en GDI.

## Parches del DLL sobre `th123.exe`

`tools/th123e_patches.py` saca 137 escrituras sobre 100 direcciones distintas: 105 al instalar y 32 dentro de ganchos. A eso se suman las 80 sustituciones de cadenas de una tabla aparte. Por clases:

### (a) Búsqueda y apertura de recursos — **cubierto por la fase 1**

| Dirección | Original | Parche |
|---|---|---|
| 0x40D227 | `call 0x41C080` (abre un recurso por nombre en los DAT) | `call` al gancho 0x657825DC: busca primero en el ZIP, convierte PNG → CV2 de 32 bits con libpng y descifra `cv0`/`cv1`; si no está, llama a 0x41C080 |

La recompilación hace lo mismo con una función nativa en 0x41C080, servida desde `th123e.cache`.

### (b) Fuentes y glifos

| Dirección | Original | Parche |
|---|---|---|
| 0x411C63 | `push 0x80` (SHIFTJIS_CHARSET en `CreateFontA`) | `push 1` (DEFAULT_CHARSET) |
| 0x411C75 | `call [CreateFontA]` | `call` al gancho 0x657824AC + `nop` |
| 0x411C73 | `push 0` (un argumento de `CreateFontA`) | 0, 5 o 6 según la fuente activa; lo cambian los ganchos de (c) |
| 0x411E53, 0x411F1A, 0x4120C2, 0x41213B | `call [GetGlyphOutlineA]` (4 sitios) | `call` al gancho 0x657822FA, que convierte con `MultiByteToWideChar` y llama a `GetGlyphOutlineW` |
| 0x434CF6, 0x438533, 0x43D7AC, 0x44406F, 0x44B987, 0x450A83, 0x453BFA, 0x462926 | `push 0x858764` («ＭＳ ゴシック») | puntero al nombre `MonoSpatialModSWR` |

### (c) Cambio de fuente por contexto (ganchos con escrituras en ejecución)

Cada gancho pone otra fuente y otro tamaño, llama a la función original y restaura MonoSpatialModSWR:

| Llamada parcheada | Función original | Fuente puesta |
|---|---|---|
| puntero en 0x859564 (antes 0x43D760) | 0x43D760 | WinterthurCondensed |
| 0x435BDD | `call 0x437CB0` | WinterthurCondensed |
| 0x450FA2 | `call 0x438500` | Bitstream Vera Sans Mono |
| 0x450FB4 | `call 0x438450` | Bitstream Vera Sans Mono |
| 0x4497D1 | `call 0x443EF0` | Bitstream Vera Sans Mono |
| 0x44DE77 | `call 0x4050A0` | Bitstream Vera Sans Mono |

Mientras dura la llamada, esos ganchos reescriben 0x411C73, el puntero del nombre en 0x438533/0x43D7AC y los dos parámetros de tamaño de 0x4385E1/0x438605 (ver (d)).

### (d) Tamaño de letra, medidas y maquetación

| Dirección | Original | Parche | Lectura probable |
|---|---|---|---|
| 0x4385E1, 0x450AF3, 0x434D58, 0x43D83E, 0x4440FE, 0x453C70 | `mov [esp+…], 0xE` | 0x10 (0xF dentro de algunos ganchos) | altura de letra, de 14 a 16 |
| 0x438605, 0x450B3E, 0x434DD5, 0x43D877, 0x444137, 0x453C36 | `mov [esp+…], 2` | 0 (1 en algunos ganchos) | parámetro que acompaña a la altura (espaciado o peso) |
| 0x462966 | `mov eax, 8` | 1 | igual, en otra función |
| 0x4379DD, 0x4381B8 | `push 0x100` | `push 0x200` | ancho del lienzo de texto |
| 0x43DA42, 0x4479C1, 0x447C9D, 0x44885F, 0x44DE5D, 0x450BDB | `push 0x100` | `push 0x110` | ancho de lienzo de texto |
| 0x43787C, 0x438062 | `shl reg, 4` | `shl reg, 5` | ancho de celda por carácter, de 16 a 32 |
| 0x436750–0x43679B | ancho de caja = longitud × 8, con tope 0x110 | `call` al gancho 0x6578218C | ancho proporcional: cuenta caracteres sin las etiquetas `<…>` y usa 5 o 7 px por carácter, según el texto lleve `<story>` |
| 0x42A230 | `mov ebx, [ebx+0x154]` | `mov ebx, 0xE` | valor fijo en lugar de un campo del objeto |
| 0x452460, 0x4523CE, 0x4525D1, 0x452610 | `push 0xE / 0x14 / 0xC / 0x12` | 0xF / 0x15 / 0x10 / 0x19 | posiciones y tamaños de una pantalla |
| 0x44BBD8, 0x44EDC5 | operando de `fadd qword [constante]` | puntero a un double del DLL | desplazamiento de texto |
| 0x44EEA3–0x44EEBC | 25 bytes de cálculo x87 | código copiado + `jmp` al gancho 0x657812F4 | idem |
| 0x44E83A, 0x44ED48 | `jnp` | `jmp` | se salta un ajuste de posición |

### (e) Texto y análisis de cadenas

| Dirección | Original | Parche |
|---|---|---|
| 0x82112A–0x82113E | bucle de un separador con mapa de bits (CRT, estilo `strtok`/`strcspn`) | `call` al gancho 0x65781396: si encuentra `\,`, borra la barra y no corta. Permite comas dentro de los campos de los CSV en inglés |
| 0x44C91C | `call 0x81FE2A` (CRT) | `call` al gancho 0x657820F8 (usa `strchr`); sin clasificar del todo |
| 0x4129F6 | `call 0x411E20` | `call` al gancho 0x657813F6 (copia con `memcpy`); sin clasificar del todo |
| 0x40F5FF–0x40F607 | `lea ecx, [esp+0x68]; push …; call …` | `push esp; push ebp; call 0x6578131A; mov …`; sin clasificar del todo |

### (f) Cadenas del ejecutable (tabla del DLL en 0x657B173C)

Hay 80 pares (dirección del operando en el exe, puntero a la cadena inglesa). Cada uno sustituye el inmediato de un `push imm32` o `mov reg, imm32` que apunta a una cadena en cp932. Afectan a **61 cadenas originales distintas**: algunas se usan en varios sitios y, en un caso (0x859218), la misma cadena recibe dos textos ingleses distintos según el sitio.

- Errores de inicialización de DirectInput, Direct3D, DirectSound y sockets (27 sitios, 0x40D66D–0x418AF1, 0x41312C, 0x413331, 0x7FB88D).
- Replays y perfiles: carpetas, guardar y borrar (0x442EAC–0x4496B0 y alrededores).
- Menú de red: puerto, dirección, espectadores, conexión y espera (0x446842–0x448F5B).

Además, 0x7FB6CE (`push 0x861B58`, título de la ventana) apunta a un título propio.

Solo **39 de las 61** cabrían sobrescribiendo la cadena original en `.rdata`, contando el relleno hasta la siguiente. Las otras 22 son más largas.

### Observación: posible error del parche original

En 0x41213B sustituye `call [GetGlyphOutlineA]` (6 bytes) por un `call rel32` (5 bytes). El `nop` de relleno debería ir en 0x412140, pero el DLL lo escribe en **0x412130**. Ahí estropea `mov [esp+0x28], eax`, que queda como `nop; inc esp; and al, 0x28`, y deja el sexto byte del `call` viejo en 0x412140. No se ha comprobado en ejecución. Puede que esa ruta no se ejecute nunca en la práctica. En cualquier caso, **no hay que reproducirlo**.

## Propuesta para la capa del host

| Clase | Qué hacer | Dónde |
|---|---|---|
| (a) recursos | Hecho (fase 1) | `recomp/host/th123e.c` |
| Fuentes TTF | Sacar las tres TTF de `th123e.dat` a la caché y cargarlas con FreeType por nombre de fuente | `th123e.c`, `other.c` (`glyph_init`) |
| (b) fuentes y glifos | `CreateFontA` del host: con el parche activo, tratar «ＭＳ ゴシック» como MonoSpatialModSWR y guardar la fuente por HFONT. `GetGlyphOutlineA`: si la fuente es de las TTF del parche, tratar el código como Latin-1 (como `MultiByteToWideChar` en el gancho), no como Shift-JIS | `other.c` |
| (c) cambio de fuente por contexto | Funciones nativas que envuelven 0x43D760, 0x437CB0, 0x438500, 0x438450, 0x443EF0 y 0x4050A0 (igual que 0x41C080): activan una «fuente forzada» del host, llaman a la original y la restauran | `natives.txt` + `th123e.c` |
| (d), (f) y los `call` de (e) | **Parches de inmediatos en el lifter.** Una tabla `dirección → valor` (cadenas, tamaños, anchos, `shl`, `jnp→jmp`) que `lift_all.py` convierte en `(t123e_on ? nuevo : original)` en esas instrucciones. Así un solo build sirve para japonés e inglés. Las cadenas inglesas van a una zona de memoria del invitado que el host rellena al arrancar | `recomp/lift_all.py`, `th123e.c` |
| Gancho de ancho proporcional (0x436750) y de `\,` (0x82112A) | Funciones nativas en lugar del bloque, con la regla del gancho (5/7 px por carácter, etiquetas `<…>` ignoradas; `\,` no separa) | `natives.txt` |

**Cobertura estimada.** Con (a) ya se ve en inglés casi todo lo que el jugador lee en pantalla (menús, cartas, diálogos, historia), aunque con la fuente Noto y el maquetado japonés. Las TTF y (b) cambian la fuente, y la mayor parte del aspecto. (c) y (d) son ajustes finos: texto cortado o desplazado en algunos menús, en la historia y en los resultados. (f) solo afecta a mensajes de error, de replays y de red, que se ven poco; en la Vita, los de red cambian con el modo ad hoc. Los tres ganchos «sin clasificar del todo» de (e) hay que estudiarlos antes de implementar.

**Orden sugerido:** TTF + (b) → (c) → tabla de inmediatos en el lifter para (d) y (f) → (e).
