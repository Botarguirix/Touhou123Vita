/* v36: MODS menu (SELECT), as in the other ports (_VitaComun/conocimiento/14_FUENTES_EN_MODS.md):
 * "Fuente / Font: < ... >" with the original font, the 15 OFL fonts packed in the VPK
 * (app0:assets/fuentes, third_party/fuentes) and any .ttf the user puts in
 * <data>/fuentes, sorted by name. The choice is kept by name in <data>/mods.ini.
 *
 * The chosen font replaces the single-byte (Latin) text only; Japanese stays in Noto.
 * It is drawn fitted to the original font (glyph_gray4_fit): its 'H' as tall as the
 * original's and every character advancing as the original one, so no text moves.
 * Text the game has already drawn keeps the old font until it draws it again.
 *
 * Controls while open: LEFT/RIGHT choose, CROSS applies and closes, CIRCLE or SELECT close
 * without changing. The game gets no keys meanwhile. SELECT opens it on release, and only
 * if START was not pressed meanwhile (START+SELECT held for 2 s still ends the run). */
#include "win32.h"
#include "glyph.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __vita__
#include <dirent.h>
#include <psp2/ctrl.h>
#include <vitaGL.h>

enum { MAX_FONTS = 36, TEX_W = 512, TEX_H = 192 };
typedef struct { char name[64], path[300]; int face; } Font;
static Font fonts[MAX_FONTS];
static unsigned font_count;        /* entry 0 is the original */
static unsigned applied, cursor;
static int open_now, dirty = 1;
static GLuint tex;
static uint32_t pixels[TEX_W * TEX_H];

int host_glyphs_ready(void); /* other.c */

static int font_cmp(const void *a, const void *b) { return strcmp(((const Font *)a)->name, ((const Font *)b)->name); }
static void scan(const char *dir) {
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    unsigned first = font_count;
    while (font_count < MAX_FONTS && (e = readdir(d))) {
        size_t n = strlen(e->d_name);
        if (n < 5 || n >= sizeof fonts[0].name || strcmp(e->d_name + n - 4, ".ttf")) continue;
        Font *f = &fonts[font_count];
        snprintf(f->name, sizeof f->name, "%.*s", (int)(n - 4), e->d_name);
        for (char *p = f->name; *p; p++) if (*p == '_') *p = ' '; /* vita-pack-vpk refuses spaces */
        snprintf(f->path, sizeof f->path, "%s/%s", dir, e->d_name);
        int dup = 0;
        for (unsigned i = 1; i < font_count && !dup; i++) dup = !strcmp(fonts[i].name, f->name);
        if (!dup) font_count++;
    }
    closedir(d);
    qsort(fonts + first, font_count - first, sizeof *fonts, font_cmp);
}
static void ini_path(char *out, size_t n) { snprintf(out, n, "%s/mods.ini", host_data_dir); }
static void save(void) {
    char path[1100];
    ini_path(path, sizeof path);
    FILE *f = fopen(path, "w");
    if (!f) return;
    fprintf(f, "font=%s\n", applied ? fonts[applied].name : "Original");
    fclose(f);
}
static int face_of(unsigned i) { /* loads it the first time */
    if (!i || i >= font_count) return 0;
    if (!fonts[i].path[0]) return fonts[i].face; /* a font of the console */
    if (!fonts[i].face && host_glyphs_ready()) {
        fonts[i].face = glyph_add_file_face(fonts[i].path, fonts[i].name);
        if (fonts[i].face < 0) trace("# mods: cannot load %s", fonts[i].path);
    }
    return fonts[i].face > 0 ? fonts[i].face : 0;
}

static void init(void) {
    static int done;
    if (done) return;
    done = 1;
    snprintf(fonts[0].name, sizeof fonts[0].name, "Original");
    font_count = 1;
    static const char *const system_fonts[4] = {"Vita Negrita", "Vita Normal", "Vita Estrecha", "Vita Serif"};
    for (int i = 0; i < 4; i++, font_count++) {
        snprintf(fonts[font_count].name, sizeof fonts[0].name, "%s", system_fonts[i]);
        fonts[font_count].face = GLYPH_SYSTEM_FACE + i;
    }
    scan("app0:assets/fuentes");
    char dir[1100];
    snprintf(dir, sizeof dir, "%s/fuentes", host_data_dir);
    scan(dir);
    char path[1100], line[128];
    ini_path(path, sizeof path);
    FILE *f = fopen(path, "r");
    while (f && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (strncmp(line, "font=", 5)) continue;
        for (unsigned i = 1; i < font_count; i++)
            if (!strcmp(fonts[i].name, line + 5)) applied = i;
    }
    if (f) fclose(f);
    cursor = applied;
    trace("# mods: %u fonts (+ original), font %s", font_count - 1, fonts[applied].name);
}

int mods_font_face(void) {
    init();
    return applied ? face_of(applied) : 0;
}

/* -- drawing: the panel is rendered into one texture when it changes ---------------------- */
static void put_text(int x, int y, const char *s, int face, int height, uint32_t rgb) {
    for (; *s; s++) {
        uint8_t ch = (uint8_t)*s;
        static uint8_t bits[64 * 64];
        GlyphMetrics m;
        uint32_t n = face > 0 ? glyph_gray4_face(height, 400, ch, face, &m, bits, sizeof bits)
                              : glyph_gray4(height, 400, ch, &m, bits, sizeof bits);
        if (n == UINT32_MAX) { x += height / 2; continue; }
        uint32_t pitch = (m.black_box_x + 3u) & ~3u;
        for (uint32_t r = 0; n && r < m.black_box_y; r++)
            for (uint32_t c = 0; c < m.black_box_x; c++) {
                int px = x + m.origin_x + (int)c, py = y - m.origin_y + (int)r;
                uint32_t a = bits[r * pitch + c] * 255u / 16u;
                if (a && px >= 0 && px < TEX_W && py >= 0 && py < TEX_H)
                    pixels[py * TEX_W + px] = a << 24 | (rgb & 0xFF) << 16 | (rgb & 0xFF00) | (rgb >> 16 & 0xFF); /* RGBA bytes */
            }
        x += m.cell_inc_x;
    }
}
static void render_panel(void) {
    for (unsigned i = 0; i < TEX_W * TEX_H; i++) pixels[i] = 0xD8000000u; /* dark, mostly opaque */
    for (unsigned x = 0; x < TEX_W; x++) pixels[x] = pixels[(TEX_H - 1) * TEX_W + x] = 0xFF40C0FFu; /* bytes R,G,B,A: orange */
    for (unsigned y = 0; y < TEX_H; y++) pixels[y * TEX_W] = pixels[y * TEX_W + TEX_W - 1] = 0xFF40C0FFu;
    char line[160];
    put_text(20, 34, "MODS", 0, 24, 0xFF40C0u);
    snprintf(line, sizeof line, "Fuente / Font:  <  %s  >", fonts[cursor].name);
    put_text(20, 74, line, 0, 20, 0xFFFFFFu);
    snprintf(line, sizeof line, "%u / %u%s", cursor + 1, font_count, cursor == applied ? "   (actual / current)" : "");
    put_text(20, 100, line, 0, 16, 0xA0A0A0u);
    put_text(20, 140, "Reimu Hakurei  -  Spell Card 123", face_of(cursor), 20, 0xFFE080u);
    put_text(20, 176, "<- ->  elegir / choose    X  aplicar / apply    O  cerrar / close", 0, 14, 0xA0A0A0u);
}
void mods_menu_draw(void) { /* inside the GL context, before the swap */
    if (!open_now) return;
    if (!tex) glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    if (dirty) {
        render_panel();
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, TEX_W, TEX_H, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
        dirty = 0;
    }
    /* the game's 640x480 coordinates (render_gl.c's projection); its next draw sets
       every state again from the D3D state block */
    static const float pos[] = {64, 144, 0, 576, 144, 0, 64, 336, 0, 576, 336, 0};
    static const float uv[] = {0, 0, 1, 0, 0, 1, 1, 1};
    static const uint8_t col[16] = {255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255};
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_ALPHA_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_TEXTURE_2D);
    glEnableClientState(GL_VERTEX_ARRAY);
    glVertexPointer(3, GL_FLOAT, 0, pos);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glTexCoordPointer(2, GL_FLOAT, 0, uv);
    glEnableClientState(GL_COLOR_ARRAY);
    glColorPointer(4, GL_UNSIGNED_BYTE, 0, col);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

/* -- input ----------------------------------------------------------------------------- */
int mods_menu_input(uint32_t buttons) {
    init();
    static uint32_t last;
    static int select_clean; /* SELECT is down and START has not been pressed with it */
    static int swallow;      /* after closing, until the buttons used are released */
    uint32_t down = buttons & ~last, up = last & ~buttons;
    last = buttons;
    if (down & SCE_CTRL_SELECT) select_clean = 1;
    if (buttons & SCE_CTRL_START) select_clean = 0; /* START+SELECT is the exit shortcut */
    if ((up & SCE_CTRL_SELECT) && select_clean) {
        select_clean = 0;
        open_now = !open_now;
        cursor = applied;
        dirty = 1;
        trace("# mods: menu %s", open_now ? "opened" : "closed");
        swallow = !open_now;
        return 1;
    }
    if (!open_now) {
        if (swallow && (buttons & (SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_SELECT))) return 1;
        swallow = 0;
        return 0;
    }
    if ((down & SCE_CTRL_RIGHT) && font_count) { cursor = (cursor + 1) % font_count; dirty = 1; }
    if ((down & SCE_CTRL_LEFT) && font_count) { cursor = (cursor + font_count - 1) % font_count; dirty = 1; }
    if (down & SCE_CTRL_CROSS) {
        applied = cursor;
        face_of(applied);
        save();
        open_now = 0;
        swallow = 1;
        trace("# mods: font %s", fonts[applied].name);
    }
    if (down & SCE_CTRL_CIRCLE) { open_now = 0; swallow = 1; }
    return 1;
}
#else
int mods_font_face(void) { return 0; }
void mods_menu_draw(void) {}
int mods_menu_input(uint32_t buttons) { (void)buttons; return 0; }
#endif
