/* v42: the Vita's own Latin fonts (scePvf) for the MODS menu, as VitaComun asks
 * (conocimiento/14). They are read from the console; the VPK carries none of them. */
#include "glyph.h"

#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <psp2/pvf.h>
#include <psp2/sysmodule.h>

static ScePvfLibId lib;
static ScePvfFontId font[4];
static int failed[4];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

static ScePvfPointer pvf_alloc(ScePvfPointer u, ScePvfU32 n) { (void)u; return malloc(n); }
static ScePvfPointer pvf_realloc(ScePvfPointer u, ScePvfPointer p, ScePvfU32 n) { (void)u; return realloc(p, n); }
static void pvf_free(ScePvfPointer u, ScePvfPointer p) { (void)u; free(p); }

static ScePvfFontId open_style(int style) { /* 0 bold, 1 regular, 2 narrow, 3 serif */
    if (font[style] || failed[style]) return font[style];
    ScePvfError err = 0;
    if (!lib) {
        sceSysmoduleLoadModule(SCE_SYSMODULE_PGF);
        ScePvfInitRec init;
        memset(&init, 0, sizeof init);
        init.maxNumFonts = 4;
        init.allocFunc = pvf_alloc;
        init.reallocFunc = pvf_realloc;
        init.freeFunc = pvf_free;
        lib = scePvfNewLib(&init, &err);
        if (lib) scePvfSetResolution(lib, 72.f, 72.f); /* one point is one pixel */
    }
    ScePvfFontStyleInfo st;
    memset(&st, 0, sizeof st);
    st.languageCode = SCE_PVF_LANGUAGE_LATIN;
    st.familyCode = style == 3 ? SCE_PVF_FAMILY_SERIF : SCE_PVF_FAMILY_SANSERIF;
    st.style = style == 0 ? SCE_PVF_STYLE_BOLD : style == 2 ? SCE_PVF_STYLE_NARROW : SCE_PVF_STYLE_REGULAR;
    if (lib) {
        ScePvfFontIndex i = scePvfFindOptimumFont(lib, &st, &err);
        if (i >= 0) font[style] = scePvfOpen(lib, i, SCE_PVF_FILEBASEDSTREAM, &err);
    }
    if (!font[style]) failed[style] = 1;
    return font[style];
}

uint32_t pvf_gray4(int style, int cap, int cell, uint16_t code, GlyphMetrics *gm, uint8_t *buf, uint32_t size) {
    if (style < 0 || style > 3 || cap <= 0) return UINT32_MAX;
    uint32_t result = UINT32_MAX;
    pthread_mutex_lock(&lock);
    ScePvfFontId f = open_style(style);
    ScePvfCharInfo ci;
    float px = cap * 1.4f;
    /* the size at which this font's 'H' is as tall as the original one */
    if (!f || scePvfSetCharSize(f, px, px) < 0 || scePvfGetCharInfo(f, 'H', &ci) < 0 || ci.glyphMetrics.height64 <= 0) goto out;
    px *= cap * 64.f / ci.glyphMetrics.height64;
    if (code != ' ' && !scePvfIsElement(f, code)) goto out;
    if (scePvfSetCharSize(f, px, px) < 0 || scePvfGetCharInfo(f, code, &ci) < 0) goto out;
    float advance = ci.glyphMetrics.horizontalAdvance64 / 64.f;
    if (cell > 0 && advance > cell) { /* narrowed to its cell, down to 60% */
        float x = cell / advance;
        if (x < 0.6f) x = 0.6f;
        if (scePvfSetCharSize(f, px * x, px) < 0 || scePvfGetCharInfo(f, code, &ci) < 0) goto out;
        advance = ci.glyphMetrics.horizontalAdvance64 / 64.f;
    }
    const ScePvfIGlyphMetricsInfo *m = &ci.glyphMetrics;
    int left = (int)floorf(m->horizontalBearingX64 / 64.f), top = (int)ceilf(m->horizontalBearingY64 / 64.f);
    int w = m->width64 > 0 && m->height64 > 0 ? (int)ceilf(m->width64 / 64.f) + 1 : 0;
    int h = w ? (int)ceilf(m->height64 / 64.f) + 1 : 0;
    if (w > 128 || h > 128) goto out;
    *gm = (GlyphMetrics){(uint32_t)w, (uint32_t)h, left, top, (int16_t)(cell > 0 ? cell : (int)(advance + 0.5f)), 0};
    uint32_t pitch = (uint32_t)(w + 3) & ~3u, bytes = pitch * (uint32_t)h;
    if (buf && size) {
        if (size < bytes) goto out;
        if (bytes) {
            memset(buf, 0, bytes);
            ScePvfUserImageBufferRec ib;
            memset(&ib, 0, sizeof ib);
            ib.pixelFormat = SCE_PVF_USERIMAGE_DIRECT8;
            ib.xPos64 = -left * 64;
            ib.yPos64 = top * 64; /* the baseline inside the bitmap */
            ib.rect.width = (ScePvfU16)w;
            ib.rect.height = (ScePvfU16)h;
            ib.bytesPerLine = (ScePvfU16)pitch;
            ib.buffer = buf;
            if (scePvfGetCharGlyphImage(f, code, &ib) < 0) goto out;
            for (uint32_t i = 0; i < bytes; i++) { /* 0..255 -> 0..16, glyph.c's contrast curve */
                float v = powf(buf[i] / 255.f, 0.6f) * 1.2f;
                buf[i] = (uint8_t)((v > 1.f ? 1.f : v) * 16.f + 0.5f);
            }
        }
    }
    result = bytes;
out:
    pthread_mutex_unlock(&lock);
    return result;
}
