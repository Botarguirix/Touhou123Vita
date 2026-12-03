#include <math.h>
#include "charview.h"
#include "../plat/log.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int add_image(CharView *v, T123Resources *bank, const char *name, unsigned index) {
    char file[160], path[256], pal[256];
    snprintf(file, sizeof file, "%s", v->pat->images[index]);
    char *dot = strrchr(file, '.');
    if (dot) strcpy(dot, ".cv2");
    snprintf(path, sizeof path, "data/character/%s/%s", name, file);
    snprintf(pal, sizeof pal, "data/character/%s/palette%03d.pal", name, v->palette);
    T123Bitmap bmp;
    if (t123_resource_bitmap(bank, path, pal, &bmp)) { v->failed++; return -1; }
    int ok = -1;
    for (int a = 0; a < v->atlas_count && ok; a++)
        ok = gfx_atlas_add(&v->atlas[a], bmp.pixels, (int)bmp.width, (int)bmp.height, &v->images[index]);
    if (ok && v->atlas_count < CHARVIEW_ATLASES &&
        gfx_atlas_create(&v->atlas[v->atlas_count], 2048, 2048, GFX_RGBA4444) == 0) {
        v->atlas_count++;
        ok = gfx_atlas_add(&v->atlas[v->atlas_count - 1], bmp.pixels, (int)bmp.width, (int)bmp.height, &v->images[index]);
    }
    t123_bitmap_free(&bmp);
    if (ok) { v->failed++; return -1; }
    v->loaded++;
    return 0;
}

/* La caché guarda los atlas ya en formato de GPU y la tabla de imágenes, para no volver a
   descifrar ni empaquetar cientos de CV2 en cada arranque (en la Vita eran ~6 s). Está en
   la carpeta de datos del usuario (cache/), nunca en el VPK ni en git. La clave es el nombre,
   la lista de acciones y el número de imágenes del PAT. */
static uint32_t key_of(const T123Pattern *pat, const int *actions) {
    uint32_t h = 2166136261u ^ pat->image_count;
    for (const int *a = actions; *a >= 0; a++) h = (h ^ (uint32_t)*a) * 16777619u;
    return h;
}

static int load_cache(CharView *v, const T123Pattern *pat, const char *path, const char *name) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    int32_t hd[3];
    int ok = fread(hd, sizeof hd, 1, f) == 1 && hd[0] == 0x5643544e && hd[1] == (int32_t)pat->image_count &&
             hd[2] > 0 && hd[2] <= CHARVIEW_ATLASES;
    int32_t *tab = ok ? malloc(pat->image_count * sizeof(int32_t)) : NULL;
    float *uv = ok ? malloc(pat->image_count * 6 * sizeof(float)) : NULL;
    ok = ok && tab && uv && fread(tab, sizeof(int32_t), pat->image_count, f) == pat->image_count &&
         fread(uv, sizeof(float) * 6, pat->image_count, f) == pat->image_count;
    for (int a = 0; ok && a < hd[2]; a++) ok = gfx_atlas_load(&v->atlas[a], f) == 0;
    if (ok) {
        v->atlas_count = hd[2];
        for (unsigned i = 0; i < pat->image_count; i++) {
            if (tab[i] < 0 || tab[i] >= v->atlas_count) continue;
            GfxImage *g = &v->images[i];
            g->atlas = &v->atlas[tab[i]];
            g->u0 = uv[i * 6]; g->v0 = uv[i * 6 + 1]; g->u1 = uv[i * 6 + 2]; g->v1 = uv[i * 6 + 3];
            g->w = (int)uv[i * 6 + 4]; g->h = (int)uv[i * 6 + 5];
            v->loaded++;
        }
    }
    free(tab);
    free(uv);
    fclose(f);
    if (ok) {
        log_printf("%s: %u imágenes desde la caché (%d atlas)", name, v->loaded, v->atlas_count);
        return 0;
    }
    for (int a = 0; a < CHARVIEW_ATLASES; a++) gfx_atlas_free(&v->atlas[a]);
    memset(v->images, 0, pat->image_count * sizeof *v->images);
    v->loaded = 0;
    v->atlas_count = 0;
    log_printf("%s: caché no válida, se regenera", name);
    return -1;
}

int charview_load(CharView *v, T123Resources *bank, const T123Pattern *pat, const char *name, const int *actions,
                  const char *cache_dir) {
    return charview_load_pal(v, bank, pat, name, actions, cache_dir, 0);
}

int charview_load_pal(CharView *v, T123Resources *bank, const T123Pattern *pat, const char *name, const int *actions,
                  const char *cache_dir, int palette) {
    memset(v, 0, sizeof *v);
    v->palette = palette;
    v->pat = pat;
    v->images = calloc(pat->image_count, sizeof *v->images);
    if (!v->images) return -1;
    char path[512] = "";
    if (cache_dir) {
        if (palette) snprintf(path, sizeof path, "%s/char_%s_p%d_%08x.bin", cache_dir, name, palette, (unsigned)key_of(pat, actions));
        else snprintf(path, sizeof path, "%s/char_%s_%08x.bin", cache_dir, name, (unsigned)key_of(pat, actions));
        if (load_cache(v, pat, path, name) == 0) return 0;
    }
    unsigned char *want = calloc(pat->image_count, 1);
    if (!want) return -1;
    for (const int *a = actions; *a >= 0; a++) {
        unsigned n = t123_pattern_variant_count(pat, *a);
        for (unsigned s = 0; s < n; s++) {
            const T123Move *m = t123_pattern_move(pat, *a, s);
            for (unsigned i = 0; m && i < m->sequence.count; i++) want[m->poses[i].image] = 1;
        }
    }
    for (unsigned i = 0; i < pat->image_count; i++) if (want[i]) add_image(v, bank, name, i);
    free(want);
    FILE *out = path[0] ? fopen(path, "wb") : NULL;
    if (out) {
        int32_t hd[3] = {0x5643544e, (int32_t)pat->image_count, v->atlas_count};
        fwrite(hd, sizeof hd, 1, out);
        for (unsigned i = 0; i < pat->image_count; i++) {
            int32_t t = -1;
            for (int a = 0; a < v->atlas_count; a++) if (v->images[i].atlas == &v->atlas[a]) t = a;
            fwrite(&t, sizeof t, 1, out);
        }
        for (unsigned i = 0; i < pat->image_count; i++) {
            const GfxImage *g = &v->images[i];
            float uv[6] = {g->u0, g->v0, g->u1, g->v1, (float)g->w, (float)g->h};
            fwrite(uv, sizeof uv, 1, out);
        }
    }
    unsigned kib = 0;
    for (int a = 0; a < v->atlas_count; a++) {
        gfx_atlas_upload_to(&v->atlas[a], out);
        kib += v->atlas[a].gpu_bytes / 1024;
    }
    if (out) fclose(out);
    log_printf("%s: %u imágenes en %d atlas RGBA4444 (%u KiB), %u fallidas%s", name, v->loaded, v->atlas_count, kib,
               v->failed, out ? "; guardadas en la caché" : "");
    return 0;
}

#define CHAR_SCALE 2.0f
void charview_draw(const CharView *v, int action, int sequence, int pose, float sx, float sy, int dir) {
    const T123Move *m = t123_pattern_move(v->pat, action, (unsigned)sequence);
    if (!m || pose < 0 || (unsigned)pose >= m->sequence.count) return;
    const T123Pose *p = &m->poses[pose];
    const GfxImage *img = &v->images[p->image];
    if (!img->atlas) return;
    /* región de la imagen que usa la pose (tx, ty, tw, th); 0 = la imagen entera */
    int tw = p->tw > 0 ? p->tw : img->w, th = p->th > 0 ? p->th : img->h;
    float du = (img->u1 - img->u0) / img->w, dv = (img->v1 - img->v0) / img->h;
    float u0 = img->u0 + p->tx * du, v0 = img->v0 + p->ty * dv, u1 = u0 + tw * du, v1 = v0 + th * dv;
    /* el ancla (ox, oy) de la pose cae sobre el punto; mirando a la izquierda se refleja */
    /* las imágenes de pose se dibujan al doble de tamaño (el ancla de la pose está en unidades de
       pantalla: la pose 0 de Reimu mide 128x128 y su ancla vale (90, 234); capturas de la recomp) */
    float w = (float)tw * CHAR_SCALE, h = (float)th * CHAR_SCALE;
    float x = dir > 0 ? sx - p->ox : sx - (w - p->ox);
    if (dir > 0) gfx_sprite(img->atlas, x, sy - p->oy, w, h, u0, v0, u1, v1, 0xffffffffu);
    else gfx_sprite(img->atlas, x, sy - p->oy, w, h, u1, v0, u0, v1, 0xffffffffu);
}

void charview_draw_rot(const CharView *v, int action, int sequence, int pose, float sx, float sy, int dir, float angle, float pivot) {
    if (angle == 0) { charview_draw(v, action, sequence, pose, sx, sy, dir); return; }
    const T123Move *m = t123_pattern_move(v->pat, action, (unsigned)sequence);
    if (!m || pose < 0 || (unsigned)pose >= m->sequence.count) return;
    const T123Pose *p = &m->poses[pose];
    const GfxImage *img = &v->images[p->image];
    if (!img->atlas) return;
    int tw = p->tw > 0 ? p->tw : img->w, th = p->th > 0 ? p->th : img->h;
    float du = (img->u1 - img->u0) / img->w, dv = (img->v1 - img->v0) / img->h;
    float u0 = img->u0 + p->tx * du, v0 = img->v0 + p->ty * dv, u1 = u0 + tw * du, v1 = v0 + th * dv;
    float w = (float)tw * CHAR_SCALE, h = (float)th * CHAR_SCALE;
    float x = dir > 0 ? sx - p->ox : sx - (w - p->ox), y = sy - p->oy;
    float xs[4] = {x, x + w, x + w, x}, ys[4] = {y, y, y + h, y + h};
    /* mismo giro que las cajas de cuerpo (spun_overlap): pantalla con y hacia abajo, ángulo spin·dir */
    float a = angle * (float)dir * 0.017453292519943295f, c = cosf(a), s = sinf(a), cx = sx, cy = sy - pivot;
    for (int i = 0; i < 4; i++) { float dx = xs[i] - cx, dy = ys[i] - cy; xs[i] = cx + dx * c - dy * s; ys[i] = cy + dx * s + dy * c; }
    if (dir > 0) gfx_quad(img->atlas, xs, ys, u0, v0, u1, v1, 0xffffffffu);
    else gfx_quad(img->atlas, xs, ys, u1, v0, u0, v1, 0xffffffffu);
}

void charview_free(CharView *v) {
    for (int a = 0; a < v->atlas_count; a++) gfx_atlas_free(&v->atlas[a]);
    free(v->images);
    memset(v, 0, sizeof *v);
}
