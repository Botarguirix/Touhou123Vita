/* Implementación GL de función fija, común a vitaGL y a OpenGL 2.1 en PC. */
#include "gfx.h"
#include "dxt.h"
#include "../plat/plat.h"

#include <stdlib.h>
#include <string.h>

#ifdef __vita__
#include <vitaGL.h>
#define gl_compressed glCompressedTexImage2D
#else
#include <SDL2/SDL.h>
#include <SDL2/SDL_opengl.h>
typedef void (APIENTRY *CompressedFn)(GLenum, GLint, GLenum, GLsizei, GLsizei, GLint, GLsizei, const void *);
static CompressedFn gl_compressed;
#endif
#ifndef GL_COMPRESSED_RGBA_S3TC_DXT5_EXT
#define GL_COMPRESSED_RGBA_S3TC_DXT5_EXT 0x83F3
#endif
#ifndef GL_UNSIGNED_SHORT_4_4_4_4
#define GL_UNSIGNED_SHORT_4_4_4_4 0x8033
#endif

enum { MAX_QUADS = 8192 };
static float pos[MAX_QUADS * 6 * 3], uv[MAX_QUADS * 6 * 2];
static uint8_t col[MAX_QUADS * 6 * 4];
static unsigned quads;
static unsigned bound;
static GfxStats cur, last;

int gfx_init(int lw, int lh) {
#ifndef __vita__
    gl_compressed = (CompressedFn)SDL_GL_GetProcAddress("glCompressedTexImage2D");
    if (!gl_compressed) return -1;
#endif
    /* zona lógica (640x480) escalada a la altura de la pantalla y centrada */
    int vh = plat_screen_h, vw = plat_screen_h * lw / lh;
    glClearColor(0, 0, 0, 1);
    glViewport((plat_screen_w - vw) / 2, 0, vw, vh);
    glEnable(GL_SCISSOR_TEST);
    glScissor((plat_screen_w - vw) / 2, 0, vw, vh);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, lw, lh, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    return 0;
}

int gfx_atlas_create(GfxAtlas *a, int w, int h, GfxFormat format) {
    memset(a, 0, sizeof *a);
    /* potencias de dos: las texturas DXT de tamaño arbitrario no son seguras en GXM */
    a->w = 4; while (a->w < w) a->w <<= 1;
    a->h = 4; while (a->h < h) a->h <<= 1;
    a->format = format;
    a->staging = calloc((size_t)a->w * a->h, 4);
    return a->staging ? 0 : -1;
}

void gfx_atlas_blit(GfxAtlas *a, const uint32_t *px, int w, int h, int x, int y) {
    for (int r = 0; r < h; r++) {
        if (y + r < 0 || y + r >= a->h) continue;
        int x0 = x < 0 ? -x : 0, x1 = x + w > a->w ? a->w - x : w;
        if (x1 > x0) memcpy(a->staging + (size_t)(y + r) * a->w + x + x0, px + (size_t)r * w + x0, (size_t)(x1 - x0) * 4);
    }
}

int gfx_atlas_add(GfxAtlas *a, const uint32_t *px, int w, int h, GfxImage *img) {
    /* estantes; 2 píxeles de margen (y alineado a 4 por los bloques DXT) */
    int pw = (w + 2 + 3) & ~3, ph = (h + 2 + 3) & ~3;
    if (a->shelf_x + pw > a->w) { a->shelf_x = 0; a->shelf_y += a->shelf_h; a->shelf_h = 0; }
    if (a->shelf_y + ph > a->h || pw > a->w) return -1;
    int x = a->shelf_x, y = a->shelf_y;
    gfx_atlas_blit(a, px, w, h, x, y);
    a->shelf_x += pw;
    if (ph > a->shelf_h) a->shelf_h = ph;
    img->atlas = a;
    img->w = w; img->h = h;
    img->u0 = (float)x / a->w; img->v0 = (float)y / a->h;
    img->u1 = (float)(x + w) / a->w; img->v1 = (float)(y + h) / a->h;
    return 0;
}

/* sube datos ya en formato de GPU (RGBA4444 o bloques DXT5) */
static int upload_raw(GfxAtlas *a, const void *data) {
    GLuint id;
    glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_2D, id);
    bound = id;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    size_t n = (size_t)a->w * a->h;
    if (a->format == GFX_RGBA4444) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, a->w, a->h, 0, GL_RGBA, GL_UNSIGNED_SHORT_4_4_4_4, data);
        a->gpu_bytes = (unsigned)(n * 2);
    } else {
        gl_compressed(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, a->w, a->h, 0, (GLsizei)n, data);
        a->gpu_bytes = (unsigned)n;
    }
    a->id = id;
    return 0;
}

static size_t raw_size(const GfxAtlas *a) { return (size_t)a->w * a->h * (a->format == GFX_RGBA4444 ? 2 : 1); }

int gfx_atlas_upload_to(GfxAtlas *a, FILE *cache) {
    uint64_t t0 = plat_us();
    size_t n = (size_t)a->w * a->h;
    void *data = malloc(raw_size(a));
    if (!data) return -1;
    if (a->format == GFX_RGBA4444) {
        uint16_t *t = data;
        const uint8_t *s = (const uint8_t *)a->staging;
        for (size_t i = 0; i < n; i++, s += 4)
            t[i] = (uint16_t)((s[0] >> 4) << 12 | (s[1] >> 4) << 8 | (s[2] >> 4) << 4 | (s[3] >> 4));
    } else {
        /* el codificador espera BGRA: se intercambian R y B en el propio staging */
        uint8_t *s = (uint8_t *)a->staging;
        for (size_t i = 0; i < n; i++, s += 4) { uint8_t r = s[0]; s[0] = s[2]; s[2] = r; }
        dxt5_encode_rows((const uint8_t *)a->staging, (uint32_t)a->w * 4, (uint32_t)a->w, (uint32_t)a->h,
                         a->format == GFX_DXT5_OPAQUE, data);
    }
    upload_raw(a, data);
    if (cache) {
        int32_t hd[3] = {a->w, a->h, (int32_t)a->format};
        fwrite(hd, sizeof hd, 1, cache);
        fwrite(data, 1, raw_size(a), cache);
    }
    free(data);
    free(a->staging);
    a->staging = NULL;
    return (int)(plat_us() - t0);
}

int gfx_atlas_upload(GfxAtlas *a) { return gfx_atlas_upload_to(a, NULL); }

int gfx_atlas_load(GfxAtlas *a, FILE *cache) {
    int32_t hd[3];
    memset(a, 0, sizeof *a);
    if (fread(hd, sizeof hd, 1, cache) != 1 || hd[0] <= 0 || hd[1] <= 0 || hd[0] > 4096 || hd[1] > 4096) return -1;
    a->w = hd[0]; a->h = hd[1]; a->format = (GfxFormat)hd[2];
    size_t sz = raw_size(a);
    void *data = malloc(sz);
    if (!data) return -1;
    if (fread(data, 1, sz, cache) != sz) { free(data); return -1; }
    upload_raw(a, data);
    free(data);
    return 0;
}

void gfx_atlas_free(GfxAtlas *a) {
    if (a->id) { GLuint id = a->id; glDeleteTextures(1, &id); }
    free(a->staging);
    memset(a, 0, sizeof *a);
}

void gfx_flush(void) {
    if (!quads) return;
    glVertexPointer(3, GL_FLOAT, 0, pos);
    glTexCoordPointer(2, GL_FLOAT, 0, uv);
    glColorPointer(4, GL_UNSIGNED_BYTE, 0, col);
    glDrawArrays(GL_TRIANGLES, 0, (GLsizei)(quads * 6));
    cur.draws++;
    quads = 0;
#ifdef __vita__
    /* vitaGL copia los arrays del cliente al dibujar, así que se pueden reutilizar */
#endif
}

void gfx_begin_frame(void) {
    memset(&cur, 0, sizeof cur);
    glClear(GL_COLOR_BUFFER_BIT);
}

void gfx_sprite(const GfxAtlas *a, float x, float y, float w, float h,
                float u0, float v0, float u1, float v1, uint32_t rgba) {
    if (a->id != bound) { gfx_flush(); glBindTexture(GL_TEXTURE_2D, a->id); bound = a->id; }
    if (quads == MAX_QUADS) gfx_flush();
    float xs[6] = {x, x + w, x + w, x, x + w, x}, ys[6] = {y, y, y + h, y, y + h, y + h};
    float us[6] = {u0, u1, u1, u0, u1, u0}, vs[6] = {v0, v0, v1, v0, v1, v1};
    float *p = pos + quads * 18, *t = uv + quads * 12;
    uint8_t *c = col + quads * 24;
    for (int i = 0; i < 6; i++) {
        p[i * 3] = xs[i]; p[i * 3 + 1] = ys[i]; p[i * 3 + 2] = 0;
        t[i * 2] = us[i]; t[i * 2 + 1] = vs[i];
        c[i * 4] = (uint8_t)(rgba >> 24); c[i * 4 + 1] = (uint8_t)(rgba >> 16);
        c[i * 4 + 2] = (uint8_t)(rgba >> 8); c[i * 4 + 3] = (uint8_t)rgba;
    }
    quads++;
    cur.sprites++;
}

void gfx_quad(const GfxAtlas *a, const float qx[4], const float qy[4], float u0, float v0, float u1, float v1, uint32_t rgba) {
    if (a->id != bound) { gfx_flush(); glBindTexture(GL_TEXTURE_2D, a->id); bound = a->id; }
    if (quads == MAX_QUADS) gfx_flush();
    static const int ix[6] = {0, 1, 2, 0, 2, 3};
    float qu[4] = {u0, u1, u1, u0}, qv[4] = {v0, v0, v1, v1};
    float *p = pos + quads * 18, *t = uv + quads * 12;
    uint8_t *c = col + quads * 24;
    for (int i = 0; i < 6; i++) {
        int k = ix[i];
        p[i * 3] = qx[k]; p[i * 3 + 1] = qy[k]; p[i * 3 + 2] = 0;
        t[i * 2] = qu[k]; t[i * 2 + 1] = qv[k];
        c[i * 4] = (uint8_t)(rgba >> 24); c[i * 4 + 1] = (uint8_t)(rgba >> 16);
        c[i * 4 + 2] = (uint8_t)(rgba >> 8); c[i * 4 + 3] = (uint8_t)rgba;
    }
    quads++;
    cur.sprites++;
}

void gfx_image(const GfxImage *img, float x, float y, int flip) {
    if (flip) gfx_sprite(img->atlas, x, y, (float)img->w, (float)img->h, img->u1, img->v0, img->u0, img->v1, 0xffffffffu);
    else gfx_sprite(img->atlas, x, y, (float)img->w, (float)img->h, img->u0, img->v0, img->u1, img->v1, 0xffffffffu);
}

void gfx_end_frame(void) {
    gfx_flush();
    cur.frames = 1;
    last = cur;
    plat_swap();
}

void gfx_stats(GfxStats *out) { *out = last; }
