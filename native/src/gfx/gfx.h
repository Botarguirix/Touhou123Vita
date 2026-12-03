/* Render por lotes: los sprites se acumulan en un búfer de vértices y se dibujan en
 * una sola llamada mientras no cambie la textura. Las texturas son atlas que se
 * componen en RAM al cargar y se suben ya en formato de GPU (DXT5 o RGBA4444). */
#ifndef NT_GFX_H
#define NT_GFX_H
#include <stdint.h>
#include <stdio.h>

typedef enum { GFX_DXT5, GFX_DXT5_OPAQUE, GFX_RGBA4444 } GfxFormat;

typedef struct {
    unsigned id;           /* nombre GL */
    int w, h;              /* tamaño de la textura */
    uint32_t *staging;     /* RGBA8 (bytes R,G,B,A) mientras se compone; NULL tras subir */
    int shelf_x, shelf_y, shelf_h;
    GfxFormat format;
    unsigned gpu_bytes;
} GfxAtlas;

typedef struct { GfxAtlas *atlas; float u0, v0, u1, v1; int w, h; } GfxImage;

int gfx_init(int logical_w, int logical_h);  /* llamar tras plat_init */
int gfx_atlas_create(GfxAtlas *a, int w, int h, GfxFormat format);
/* copia pixels (RGBA8, w*h) al atlas; devuelve 0 y rellena img si cabe */
int gfx_atlas_add(GfxAtlas *a, const uint32_t *pixels, int w, int h, GfxImage *img);
/* coloca pixels en una posición fija del atlas (para componer un escenario) */
void gfx_atlas_blit(GfxAtlas *a, const uint32_t *pixels, int w, int h, int x, int y);
int gfx_atlas_upload(GfxAtlas *a);           /* codifica, sube y libera staging; devuelve µs */
/* igual, guardando además los datos de GPU en cache (si no es NULL) para no volver a
   decodificar en el siguiente arranque */
int gfx_atlas_upload_to(GfxAtlas *a, FILE *cache);
int gfx_atlas_load(GfxAtlas *a, FILE *cache);  /* lee lo guardado por gfx_atlas_upload_to y lo sube */
void gfx_atlas_free(GfxAtlas *a);

void gfx_begin_frame(void);
/* rectángulo de pantalla (coordenadas lógicas) con una sub-región del atlas */
void gfx_sprite(const GfxAtlas *a, float x, float y, float w, float h,
                float u0, float v0, float u1, float v1, uint32_t rgba);
/* cuadrilátero libre (4 esquinas en orden: arriba-izq, arriba-der, abajo-der, abajo-izq) */
void gfx_quad(const GfxAtlas *a, const float xs[4], const float ys[4], float u0, float v0, float u1, float v1, uint32_t rgba);
void gfx_image(const GfxImage *img, float x, float y, int flip_x);
void gfx_flush(void);     /* dibuja lo acumulado */
void gfx_end_frame(void);

typedef struct { unsigned draws, sprites, frames; } GfxStats;
void gfx_stats(GfxStats *out); /* del último fotograma */
#endif
