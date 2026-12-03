# Fase 0 del motor nativo (`native/`)

Escrito el 11 de noviembre de 2026. Primer paso de [ROADMAP_NATIVO.md](ROADMAP_NATIVO.md): base del motor propio con build de PC (SDL2) y de PS Vita (vitaGL).

## Qué hay

| Archivo | Contenido |
|---|---|
| `native/src/plat/plat.h` | API de plataforma: pantalla, input, tiempo, archivos, audio |
| `native/src/plat/plat_vita.c` | Vita: vitaGL (960x544, 3 búferes, vsync), `sceCtrl`, `sceAudioOut` en hilo propio (prioridad 64), relojes CPU 444 / bus 222 / GPU 222, datos en `ux0:data/touhou123vita/` |
| `native/src/plat/plat_sdl.c` | PC: SDL2 + OpenGL 2.1 de función fija, teclado, audio SDL |
| `native/src/plat/log.c` | log asíncrono: el hilo principal copia la línea a un búfer circular de 64 KiB y un hilo aparte hace `fwrite`+`fflush`; cuenta las líneas perdidas si el búfer se llena |
| `native/src/audio/mixer.c` | mezclador PCM16 a 48 kHz estéreo (16 voces, remuestreo 16.16); el hilo principal deja órdenes en una cola sin cerrojos de un productor/un consumidor, así que nunca espera al audio. Lee SE `.cv3` (WAVEFORMATEX + tamaño + PCM) |
| `native/src/gfx/gfx_gl.c` | render por lotes: los sprites se acumulan (hasta 8192 por lote) y se dibujan con un solo `glDrawArrays` mientras no cambie la textura. Atlas compuestos en RAM al cargar y subidos en formato de GPU: DXT5 (codificador copiado de `recomp/host/dxt.c`) o RGBA4444. Tamaños potencia de dos |
| `native/src/res/` | copia de `legacy/src` (DAT, CV2, PAL, PAT v5, contador de animación) con los `#include` adaptados; sin cambios de lógica. `legacy/` no se tocó |
| `native/src/main.c` | escena de prueba: escenario `bg00` (o `NT_STAGE`) y Reimu en reposo (acción 0 de `reimu.pat`, 10 poses de 6 fotogramas, en bucle), lógica a paso fijo de 60 Hz, informe de rendimiento cada segundo |
| `native/build.py` | `python native/build.py pc|vita|all` → `artifacts/native/pc/th123native.exe`, `artifacts/native/vita/T123Native.vpk` |
| `native/tools/probe.c` | sonda de PC usada para ver tamaños de tiles y la acción 0 de Reimu |

Escena: el escenario es una rejilla de 6x5 tiles CV2 (`0000_00`…`0000_29`; en bg00 de 256 px salvo la última columna de 120 y la última fila de 176 → 1400x1200) compuesta en un único atlas DXT5 de 2048x2048. Las 10 poses de Reimu (CV2 de 8 bits con `palette000.pal`, 128x128) van a un atlas RGBA4444 de 1024x512. Cada fotograma son **2 llamadas de dibujo** (escenario + Reimu). La zona lógica de 640x480 se escala a 725x544 centrada.

Controles: izquierda/derecha mueven a Reimu; B (X en la Vita, `X` en PC) suena `data/se/001.cv3`; R/L añaden/quitan 64 Reimus de prueba (todos en el mismo lote); START+SELECT 2 s sale en la Vita (Esc en PC). El log se escribe en `ux0:data/touhou123vita/native-log.txt` (PC: `native-log.txt` junto al exe). Variables de PC: `NT_DATA` (carpeta de DAT), `NT_STAGE`, `NT_FRAMES` (salir tras N fotogramas), `NT_SHOT` (BMP del fotograma 120), `NT_NOVSYNC`.

Línea de informe por segundo: `fps` (fotogramas presentados), `pasos` (pasos lógicos de 60 Hz), peor intervalo entre fotogramas, fotogramas de más de 20 ms, tiempo de CPU en preparar el dibujo, tiempo dentro del swap, draws y sprites del último fotograma, periodos de audio mezclados y líneas de log perdidas.

## Qué se midió

**PC** (Windows, `NT_DATA=original`, vsync activo), log literal:

```
escenario bg00: 30/30 tiles, 1400x1200
escenario: textura 2048x2048 DXT5, 4096 KiB en GPU, codificar+subir 40338 us
reimu.pat: 834 imágenes, 1008 secuencias; reposo: 10 poses, loop 1
reimu: data/character/reimu/stand002 .cv2 128x128, región PAT (0,0,128,128), ancla (90,234)
carga total 490 ms
fps 60, pasos 60, peor intervalo 18.3 ms, >20 ms: 0, dibujo cpu 0.27 ms media / 1.02 max, swap 16.32 ms media, draws 2, sprites 2, audio 96 periodos ...
```

La captura (`NT_SHOT`) muestra bg00 con Reimu animada sobre el suelo.

**Vita** (consola real, FW 3.65, `T123Native.vpk` de 609 KiB; log del usuario del 11 nov 2026, 137 s):

- Arranca. CPU 444 MHz aceptado (`00000000`), bus y GPU a 222 MHz. Libre al empezar: 104 MiB de memoria de usuario y 36 MiB de vitaGL.
- Carga total 5 023 ms: abrir los DAT 0,5 s; leer los 30 tiles 2,7 s; **codificar y subir el escenario en DXT5, 1 134 ms**; atlas de Reimu 35 ms.
- **Escena (escenario + Reimu): 60 FPS sostenidos** durante unos 100 s en total, con 59 FPS en algún segundo por el redondeo de la ventana de medida. Peor intervalo entre 16,7 y 17,1 ms, ningún fotograma de más de 20 ms, 0,05 ms de CPU para preparar el dibujo, 2 llamadas de dibujo y 0 líneas de log perdidas. El primer segundo da 2 FPS: es la primera presentación tras la carga.
- Audio: unos 47 periodos de 1024 muestras por segundo (lo nominal a 48 kHz son 46,9), hasta 3 voces simultáneas. Pulsar X no tocó al hilo principal.
- Prueba de carga (todo en las mismas 2 llamadas de dibujo): 60 FPS con 322 sprites. Con 514 bajan a 37–57, con 1 154 a 23 y con 2 049 a 11. La CPU sigue en 1,3 ms y el tiempo crece dentro del swap (88 ms), así que el límite está en la GPU y no en las llamadas. Lo más probable es el relleno de píxeles: cada Reimu es un quad de 128x128 con mezcla alfa. Esto no se ha medido por separado.

Conclusión: el criterio de la fase 0 (arrancar en la Vita y mostrar un escenario con Reimu a 60 FPS medidos) se cumple.

Pendiente de mejorar: la codificación DXT5 del escenario en la Vita (1,1 s) y la lectura de los tiles (2,7 s) deberían hacerse en otro hilo o guardarse ya codificadas en una caché.

## Limitaciones conocidas

- La cámara y la línea de suelo no son las del juego: el ancla del actor (`x - ox`, `y - oy`, como en `legacy/`) se coloca 10 px por encima del borde inferior de la vista para que los pies queden en el suelo de bg00. La cámara real se recupera en la fase 2.
- Solo se leen los escenarios con tiles `0000_NN.cv2` (bg0x, bg1x); los de rejilla `[fila][col]` (bg3x) aún no.
- No hay BGM (ogg) ni texto en pantalla todavía.
- DXT5 en el escenario pierde algo de calidad respecto a RGBA8 (codificador rápido, no óptimo).
