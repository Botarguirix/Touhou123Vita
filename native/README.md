# Motor nativo de Touhou 12.3 (`native/`)

Reimplementación en C, escrita a mano, de Touhou 12.3 Hisoutensoku 1.10a para PS Vita y PC. La recompilación estática (`recomp/`) sigue en el repositorio, ahora como **oráculo**: genera trazas por fotograma del juego original, y el motor nativo tiene que dar exactamente las mismas.

- Por qué y con qué fases: [docs/ROADMAP_NATIVO.md](../docs/ROADMAP_NATIVO.md).
- Estado resumido: [docs/NATIVE_ROADMAP_ESTADO.md](../docs/NATIVE_ROADMAP_ESTADO.md). Plan de Reimu: [docs/NATIVE_ROADMAP_REIMU.md](../docs/NATIVE_ROADMAP_REIMU.md).
- Detalle de cada fase: [NATIVE_F0.md](../docs/NATIVE_F0.md) (base), [NATIVE_F1.md](../docs/NATIVE_F1.md) (oráculo) y [NATIVE_F2.md](../docs/NATIVE_F2.md) (núcleo de combate; es el diario más reciente).

## Estructura

| Carpeta | Contenido |
|---|---|
| `src/plat/` | Plataforma: SDL2 en PC (`plat_sdl.c`), `sceCtrl`/`sceAudioOut`/vitaGL en Vita (`plat_vita.c`), log |
| `src/res/` | Lectura de DAT, PAT y animaciones (a partir de `legacy/`) |
| `src/gfx/` | Render por lotes sobre OpenGL/vitaGL, atlas, DXT |
| `src/audio/` | Mezclador |
| `src/game/` | Combate (`battle.c`), entrada, replays, RNG y visor de personajes |
| `src/main.c` | Escena de prueba: menú, selección, combate o Práctica |
| `tools/` | `sim` (simulación sin ventana), comparación de trazas y grabación de trazas con la recomp |

## Compilar

Requisitos: Python 3, MSYS2 (`C:\msys64\ucrt64`, gcc y SDL2) para PC, VitaSDK con vitaGL para la Vita.

```
python native/build.py pc      # artifacts/native/pc/th123native.exe
python native/build.py vita    # artifacts/native/vita/T123Native.vpk (TITLE_ID THNT12300)
```

El VPK no lleva datos del juego. Los DAT del usuario (`th123a/b/c.dat`, y opcionalmente `th105a/b.dat` y `th123e.dat`) se leen al arrancar de `ux0:data/touhou123vita/` en la Vita, y en PC de la carpeta que indique `NT_DATA`. El log se escribe en `native-log.txt` (en la Vita, en esa misma carpeta).

## Variables de prueba (PC)

`NT_DATA` (carpeta de los DAT), `NT_STAGE` (escenario, `bg12` por defecto), `NT_PRACTICE` (Práctica contra Sanae), `NT_NOMENU` (entrar directo al combate), `NT_P1CH`/`NT_P2CH` (0 Reimu, 1 Sanae), `NT_FRAMES` (salir tras N fotogramas), `NT_SHOT` (captura BMP), `NT_NOVSYNC`. `battle.c` y `sim` leen otras variables de exploración, que están documentadas en NATIVE_F2.md.

## Comprobar contra el original

1. Grabar una traza con la recomp de PC: `python native/tools/oracle_record.py <guion> [--practice] [--deck]`. Los guiones están en `tools/oracle_scripts/`.
2. Reproducirla en el motor nativo y comparar: `bash native/tools/simcheck.sh <traza.tsv>`. La comparación indica el primer paso y el campo que difieren, con una tolerancia de 0,01 en los flotantes por la deriva x87 del host de PC.

Las trazas, los replays y todo lo extraído van a `artifacts/`, que está ignorado por git.

## Reglas

Las de [AGENTS.md](../AGENTS.md): nada comercial en git, documentación en español y no inventar resultados. El código se escribe a partir del comportamiento medido en las trazas; nunca se transcribe la salida del descompilador.
