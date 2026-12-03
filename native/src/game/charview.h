/* Gráficos de un personaje para el render: todas las imágenes que usan las poses de una
 * lista de acciones, empaquetadas al cargar en atlas RGBA4444 (varios si no caben). */
#ifndef NT_CHARVIEW_H
#define NT_CHARVIEW_H
#include "../gfx/gfx.h"
#include "../res/pattern.h"

enum { CHARVIEW_ATLASES = 8 };
typedef struct {
    const T123Pattern *pat;
    GfxAtlas atlas[CHARVIEW_ATLASES];
    int atlas_count;
    GfxImage *images;     /* uno por imagen del PAT; atlas NULL si no se cargó */
    unsigned loaded, failed;
    int palette;          /* paleta del personaje (paletteNNN.pal) */
} CharView;

/* name: carpeta en data/character/ (reimu, sanae...); actions termina en -1 */
/* cache_dir: carpeta de la caché (NULL = sin caché) */
int charview_load(CharView *v, T123Resources *bank, const T123Pattern *pat, const char *name, const int *actions,
                  const char *cache_dir);
/* igual, con otra paleta (el espejo usa la 001) */
int charview_load_pal(CharView *v, T123Resources *bank, const T123Pattern *pat, const char *name, const int *actions,
                      const char *cache_dir, int palette);
void charview_free(CharView *v); /* libera los atlas (la GPU de la Vita no da para todos a la vez) */
/* dibuja la pose (acción, secuencia, pose) con el ancla en (sx, sy) de pantalla */
/* igual, girada angle grados (sentido del original, +0x12c) alrededor del punto (sx, sy − pivot) */
void charview_draw_rot(const CharView *v, int action, int sequence, int pose, float sx, float sy, int dir, float angle, float pivot);
void charview_draw(const CharView *v, int action, int sequence, int pose, float sx, float sy, int dir);
#endif
