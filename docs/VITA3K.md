# Touhou en Vita3K (pruebas, no para jugar)

Vita3K no es una plataforma de juego soportada. Sirve para pruebas en el PC; por ejemplo, el **juego en red contra una Vita real**. Esta prueba se hizo el 2026-12-22: la .74 como servidor y Vita3K como cliente, conexión, selección de personaje y escenario y pelea hasta el segundo asalto.

## Montaje (nada de esto va a git)

- **Emulador:** `artifacts/vita3k/` es una copia de Vita3K v0.2.1 (4183) con su propia carpeta de datos en `artifacts/vita3k/pref/`. Esa carpeta lleva:
  - el firmware (`os0`, `vs0`, `sa0`…);
  - `ur0:data/libshacccg.suprx`;
  - `ux0:data/touhou123vita/` con tus archivos del juego y `configex123.ini`;
  - la app en `ux0:app/THSV12302/` (el VPK descomprimido).
  - En `config.yml`, `pref-path` apunta a esa carpeta, con `backend-renderer: Vulkan`. OpenGL hace fallar a Vita3K al arrancar. Lánzalo con `--keep-config`, o Vita3K guarda en la configuración cualquier opción de la línea de órdenes.
- **vitaGL sin logo de arranque:** en Vita3K, el hilo que dibuja el logo de vitaGL a veces no termina, y el primer `glClear` del juego se queda esperándolo para siempre.
  - Por eso la compilación para Vita3K usa una vitaGL de la misma versión que la de VitaSDK (`ee07531`), compilada con `NO_SPLASHSCREEN=1` en `artifacts/vitagl-nosplash/`.
  - Se compila con `make NO_DEBUG=1 NO_SPLASHSCREEN=1`, usando el `make` de MSYS2.
  - Para enlazarla: `T123_VITAGL_DIR=<esa carpeta> python recomp/build_vita.py`. Sin la variable se usa la de VitaSDK, que es la que va en los releases.
- **Lanzamiento:** `./Vita3K.exe --keep-config --log-level 2 --frontend sdl -r THSV12302 > run.out`, desde un shell que siga abierto. Si el shell que lo lanzó termina, el juego se para después del primer fotograma.

## Archivos de ayuda en `ux0:data/touhou123vita/`

Son archivos vacíos salvo `pad-cmd.txt`. En la Vita no cambian nada si no existen.

| Archivo | Efecto |
|---|---|
| `tty.txt` | Cada línea del registro sale también por `sceClibPrintf`. Vita3K la escribe en su log al momento: sus archivos solo llegan al PC al cerrarse, así que `recomp-trace.log` no se puede leer mientras el juego corre. |
| `pad-remote.txt` | Activa el mando por archivo. El juego lee `pad-cmd.txt` cada 10 fotogramas y lo borra. Cada línea es `BOTÓN fotogramas` (CROSS, CIRCLE, SQUARE, TRIANGLE, UP, DOWN, LEFT, RIGHT, L, R, START, SELECT; se combinan con `+`), `WAIT n` o `SHOT`. |
| `sync-log.txt` | Cada 30 fotogramas de pelea escribe en el registro el fotograma, la vida y la posición de los dos personajes. Comparando los registros de las dos máquinas se sabe si vieron la misma pelea. |
| `buffers2.txt`, `v3k-delay.txt` | Doble búfer de pantalla, o 1 s de espera antes de la primera llamada GL. Se probaron contra el cuelgue del logo de vitaGL; con la vitaGL sin logo no hacen falta. |

**Sin imagen.** No hay forma de ver la pantalla de Vita3K mientras la sesión de Windows está bloqueada:
- `SHOT` y la captura de ventana con `PrintWindow` salen en negro;
- `CopyFromScreen` no tiene acceso al escritorio;
- la tecla de captura de Vita3K no responde a mensajes enviados a su ventana.

Por eso el cliente se maneja a ciegas, con las mismas secuencias que en una Vita, y se comprueba por el registro y por las capturas de la Vita real.

## Juego en red contra una Vita

1. Las dos partes con `wifi.txt`.
2. En la Vita servidor, `peer-ip.txt` con la IP del PC (por ejemplo `192.168.1.60`).
3. En Vita3K, `peer-ip.txt` con `IP-de-la-Vita:puerto-del-servidor` (por ejemplo `192.168.1.50:17595`).
   - Vita3K informa como dirección propia la del adaptador virtual de WSL (172.27.x.x), pero envía y recibe por la red normal del PC.
4. Servidor: *Vs Network → Server Setup*.
5. Cliente, por `pad-cmd.txt`: × en el título, ↓×4, ×, ↓, y luego × cada 3 s varias veces. Así se pasa el diálogo de la dirección y se responde *Play a match? → Yes*.

## Resultado de sincronía (2026-12-22)

Partida completa, la .74 (Reimu) contra Vita3K (Sanae), hasta el K.O. Con `sync-log.txt` en los dos lados, los dos registros coinciden en los **252 instantes que registraron ambos** (vida y posición de los dos personajes, en dos asaltos y sus transiciones): **no hubo desincronización**.

Problemas de Vita3K encontrados por el camino:
- A veces se cierra solo al arrancar, sin dejar error. Conviene lanzarlo con `Start-Process` de PowerShell y comprobar que sigue vivo; un bucle de reintentos en bash llegó a dejar varias copias abiertas a la vez.
- La cola de `pad-cmd.txt` sigue en memoria aunque se borre el archivo: no metas ○ en las pulsaciones al azar, que en la selección de personaje cancela la conexión.
