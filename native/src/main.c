/* Fase 0 del motor nativo: un escenario (bg00 por defecto) y Reimu en su pose de
 * reposo (acción 0 de su PAT) animada, con bucle fijo de 60 Hz y medidas en el log.
 *
 * Controles: izquierda/derecha mueven a Reimu, B (X en la Vita) reproduce un SE,
 * L/R quitan/añaden 64 Reimus de prueba (carga de sprites en el mismo lote),
 * START+SELECT 2 s sale (Vita) / Esc (PC). */
#include "audio/mixer.h"
#include "gfx/gfx.h"
#include "plat/log.h"
#include "plat/plat.h"
#include "res/pattern.h"
#include "game/battle.h"
#include "game/charview.h"
#include "game/replay.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { LW = 640, LH = 480, STAGE_COLS = 6, STAGE_ROWS = 5, MAX_FRAMES = 64 };

static T123Resources bank;
static GfxAtlas stage_atlas, char_atlas;
static int stage_w, stage_h;
static T123Pattern reimu_pat;
static const T123Move *idle;
static GfxImage idle_img[MAX_FRAMES];
static MixSound se, se_graze; /* 001 y 037 (SFX_GRAZE de SokuLib) */

static uint64_t t_load_start;

static char cache_dir[512];

static int load_stage(const char *name) {
    /* caché: el atlas DXT5 ya codificado (en la Vita codificar costaba 1,1 s y leer los
       tiles 2,7 s) */
    char cpath[600];
    snprintf(cpath, sizeof cpath, "%s/stage_%s_v1.bin", cache_dir, name);
    FILE *cf = fopen(cpath, "rb");
    if (cf) {
        int32_t wh[2];
        int ok = fread(wh, sizeof wh, 1, cf) == 1 && gfx_atlas_load(&stage_atlas, cf) == 0;
        fclose(cf);
        if (ok) {
            stage_w = wh[0];
            stage_h = wh[1];
            log_printf("escenario %s desde la caché: %dx%d", name, stage_w, stage_h);
            return 0;
        }
        log_printf("caché del escenario no válida, se regenera");
    }
    /* rejilla de 6x5 tiles (0000_00..29); columnas y filas pueden ser más estrechas al final */
    T123Bitmap tiles[STAGE_ROWS][STAGE_COLS];
    memset(tiles, 0, sizeof tiles);
    int colw[STAGE_COLS] = {0}, rowh[STAGE_ROWS] = {0}, loaded = 0;
    for (int r = 0; r < STAGE_ROWS; r++)
        for (int c = 0; c < STAGE_COLS; c++) {
            char path[128];
            snprintf(path, sizeof path, "data/background/%s/0000_%02d.cv2", name, r * STAGE_COLS + c);
            if (t123_resource_bitmap(&bank, path, NULL, &tiles[r][c])) continue;
            loaded++;
            if ((int)tiles[r][c].width > colw[c]) colw[c] = (int)tiles[r][c].width;
            if ((int)tiles[r][c].height > rowh[r]) rowh[r] = (int)tiles[r][c].height;
        }
    stage_w = stage_h = 0;
    for (int c = 0; c < STAGE_COLS; c++) stage_w += colw[c];
    for (int r = 0; r < STAGE_ROWS; r++) stage_h += rowh[r];
    log_printf("escenario %s: %d/30 tiles, %dx%d", name, loaded, stage_w, stage_h);
    if (!loaded || gfx_atlas_create(&stage_atlas, stage_w, stage_h, GFX_DXT5_OPAQUE)) return -1;
    int y = 0;
    for (int r = 0; r < STAGE_ROWS; r++) {
        int x = 0;
        for (int c = 0; c < STAGE_COLS; c++) {
            if (tiles[r][c].pixels)
                gfx_atlas_blit(&stage_atlas, tiles[r][c].pixels, (int)tiles[r][c].width, (int)tiles[r][c].height, x, y);
            t123_bitmap_free(&tiles[r][c]);
            x += colw[c];
        }
        y += rowh[r];
    }
    cf = fopen(cpath, "wb");
    if (cf) { int32_t wh[2] = {stage_w, stage_h}; fwrite(wh, sizeof wh, 1, cf); }
    int us = gfx_atlas_upload_to(&stage_atlas, cf);
    if (cf) fclose(cf);
    log_printf("escenario: textura %dx%d DXT5, %u KiB en GPU, codificar+subir %d us",
               stage_atlas.w, stage_atlas.h, stage_atlas.gpu_bytes / 1024, us);
    return 0;
}

static int load_reimu(void) {
    if (t123_resource_pattern(&bank, "data/character/reimu/reimu.pat", &reimu_pat)) {
        log_printf("ERROR: no se pudo leer reimu.pat");
        return -1;
    }
    idle = t123_pattern_move(&reimu_pat, 0, 0);
    if (!idle) { log_printf("ERROR: reimu.pat sin acción 0"); return -1; }
    log_printf("reimu.pat: %u imágenes, %u secuencias; reposo: %u poses, loop %u",
               reimu_pat.image_count, reimu_pat.move_count, idle->sequence.count, idle->sequence.loop);
    if (gfx_atlas_create(&char_atlas, 1024, 512, GFX_RGBA4444)) return -1;
    for (unsigned i = 0; i < idle->sequence.count && i < MAX_FRAMES; i++) {
        const T123Pose *p = &idle->poses[i];
        char file[160], path[256];
        snprintf(file, sizeof file, "%s", reimu_pat.images[p->image]);
        char *dot = strrchr(file, '.');
        if (dot) strcpy(dot, ".cv2");
        snprintf(path, sizeof path, "data/character/reimu/%s", file);
        T123Bitmap bmp;
        if (t123_resource_bitmap(&bank, path, "data/character/reimu/palette000.pal", &bmp)) {
            log_printf("ERROR: no se pudo decodificar %s", path);
            return -1;
        }
        if (gfx_atlas_add(&char_atlas, bmp.pixels, (int)bmp.width, (int)bmp.height, &idle_img[i])) {
            log_printf("ERROR: el atlas de Reimu no tiene sitio para %s", path);
            t123_bitmap_free(&bmp);
            return -1;
        }
        if (!i) log_printf("reimu: %s %ux%u, región PAT (%d,%d,%d,%d), ancla (%d,%d)", path, bmp.width, bmp.height,
                           p->tx, p->ty, p->tw, p->th, p->ox, p->oy);
        t123_bitmap_free(&bmp);
    }
    int us = gfx_atlas_upload(&char_atlas);
    log_printf("reimu: atlas %dx%d RGBA4444, %u KiB en GPU, subir %d us", char_atlas.w, char_atlas.h,
               char_atlas.gpu_bytes / 1024, us);
    return 0;
}

static void load_se(void) {
    unsigned char *b;
    size_t n;
    if (t123_resource_read(&bank, "data/se/001.cv3", &b, &n) == 0) {
        if (mix_sound_from_cv3(b, n, &se) == 0)
            log_printf("SE 001.cv3: %u muestras, %u canales, %u Hz", se.frames, se.channels, se.rate);
        free(b);
    }
    if (t123_resource_read(&bank, "data/se/037.cv3", &b, &n) == 0) {
        if (mix_sound_from_cv3(b, n, &se_graze) == 0) log_printf("SE 037.cv3 (graze): %u muestras", se_graze.frames);
        free(b);
    }
}

static void write_shot(const char *path);

/* HUD sin fuentes: rectángulos de color con un atlas de un píxel blanco */
static GfxAtlas white_atlas;
static GfxImage white_img;
static void hud_init(void) {
    uint32_t px[16 * 16];
    for (int i = 0; i < 256; i++) px[i] = 0xffffffffu;
    int c = gfx_atlas_create(&white_atlas, 64, 64, GFX_RGBA4444);
    int d = c == 0 ? gfx_atlas_add(&white_atlas, px, 16, 16, &white_img) : -1;
    if (c == 0 && d == 0) gfx_atlas_upload(&white_atlas);
    log_printf("HUD: atlas %d, imagen %d, atlas.id %u", c, d, white_atlas.id);
}
static void rect(float x, float y, float w, float h, uint32_t rgba) {
    if (w <= 0 || h <= 0 || !white_img.atlas) return;
    float u = (white_img.u0 + white_img.u1) * 0.5f, v = (white_img.v0 + white_img.v1) * 0.5f;
    gfx_sprite(white_img.atlas, x, y, w, h, u, v, u, v, rgba);
}
/* barra que se llena desde el borde: side 0 desde la izquierda, 1 desde la derecha */
static void bar(float x, float y, float w, float h, float frac, int side, uint32_t fill) {
    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;
    rect(x - 1, y - 1, w + 2, h + 2, 0x000000c0u);
    float fw = w * frac;
    rect(side ? x + w - fw : x, y, fw, h, fill);
}
static uint32_t card_color(int id) {
    if (id >= 200 && id < 300) return 0xe04040ffu;  /* hechizo */
    if (id >= 100 && id < 200) return 0x4080e0ffu;  /* habilidad */
    return 0x40c060ffu;                             /* sistema */
}
static void hud_side(const Fighter *f, int side) {
    float w = 250, x = side ? LW - 20 - w : 20.0f;
    float hp = (float)f->hp / 10000.0f;
    bar(x, 14, w, 12, hp, side, hp > 0.5f ? 0x40d040ffu : hp > 0.25f ? 0xe0c020ffu : 0xe03030ffu);
    bar(x, 30, w, 6, (float)f->spirit / 1000.0f, side, 0x4090ffffu);
    bar(x, 40, w, 5, (float)f->card_gauge / 500.0f, side, 0xff9020ffu);
    for (int i = 0; i < f->hand_count; i++) {
        float cx = side ? x + w - 24.0f * (i + 1) : x + 24.0f * i;
        if (i == 0) rect(cx - 2, 49, 24, 34, 0xffffffffu);
        rect(cx, 51, 20, 30, card_color(f->hand[i]));
        /* hechizo: una marca por punto de coste */
        static const short cost[20] = {2, 5, 0, 0, 2, 0, 4, 3, 1, 2, 4, 0, 0, 0, 3, 0, 0, 0, 0, 5};
        if (f->hand[i] >= 200 && f->hand[i] < 220)
            for (int k = 0; k < cost[f->hand[i] - 200]; k++) rect(cx + 2, 53 + k * 5.0f, 16, 3, 0xffffffffu);
    }
}



/* fuente mínima de 5x7 (solo las letras que usa el HUD), dibujada con rectángulos */
static const char *glyph(char c) {
    switch (c) {
    case 'A': return " ### #   ##   #######   ##   ##   #";
    case 'B': return "#### #   ##   ##### #   ##   #### ";
    case 'C': return " ### #   ##    #    #    #   # ### ";
    case 'D': return "#### #   ##   ##   ##   ##   #### ";
    case 'M': return "#   ### ### # ##   ##   ##   ##   #";
    case 'V': return "#   ##   ##   ##   ##   # # #   #  ";
    case '-': return "               #####               ";
    case '>': return " #     #     #   #   #   #         ";
    case 'E': return "######    #    #### #    #    #####";
    case 'F': return "######    #    #### #    #    #    ";
    case 'G': return " ### #   ##    # ####   ##   # ### ";
    case 'H': return "#   ##   ##   #######   ##   ##   #";
    case 'I': return " ###   #    #    #    #    #   ### ";
    case 'K': return "#   ##  # # #  ##   # #  #  # #   #";
    case 'L': return "#    #    #    #    #    #    #####";
    case 'N': return "#   ###  ## # ##  ###   ##   ##   #";
    case 'O': return " ### #   ##   ##   ##   ##   # ### ";
    case 'P': return "#### #   ##   ##### #    #    #    ";
    case 'R': return "#### #   ##   ##### # #  #  # #   #";
    case 'S': return " #####    #     ###     #    ##### ";
    case 'T': return "#####  #    #    #    #    #    #  ";
    case 'U': return "#   ##   ##   ##   ##   ##   # ### ";
    case 'W': return "#   ##   ##   ## # ## # ### ##   #";
    case 'Y': return "#   ##   # # #   #    #    #    #  ";
    case '0': return " ### #   ##  ### # ###  ##   # ### ";
    case '1': return "  #   ##    #    #    #    #   ### ";
    case '2': return " ### #   #    #   #   #   #   #####";
    case '3': return "####     #    #  ##     #    #### ";
    case '!': return "  #    #    #    #    #         #  ";
    default: return NULL;
    }
}
static void text(float x, float y, float px, const char *s, uint32_t rgba) {
    for (; *s; s++, x += 6 * px) {
        const char *g = glyph(*s);
        if (!g) continue;
        for (int r = 0; r < 7; r++) for (int c = 0; c < 5; c++) if (g[r * 5 + c] == '#') rect(x + c * px, y + r * px, px, px, rgba);
    }
}
static void text_center(float y, float px, const char *s, uint32_t rgba) {
    float w = (float)strlen(s) * 6 * px - px;
    text((LW - w) * 0.5f + 2, y + 2, px, s, 0x000000c0u); /* sombra */
    text((LW - w) * 0.5f, y, px, s, rgba);
}

/* botones lógicos → entrada de la simulación (L: cambiar de carta, R: usar la carta) */
static uint16_t to_rep(uint32_t b) {
    uint16_t in = 0;
    if (b & BTN_UP) in |= REP_UP;
    if (b & BTN_DOWN) in |= REP_DOWN;
    if (b & BTN_LEFT) in |= REP_LEFT;
    if (b & BTN_RIGHT) in |= REP_RIGHT;
    if (b & BTN_A) in |= REP_A;
    if (b & BTN_B) in |= REP_B;
    if (b & BTN_C) in |= REP_C;
    if (b & BTN_D) in |= REP_D;
    if (b & BTN_L) in |= REP_CHANGE;
    if (b & BTN_R) in |= REP_SPELL;
    return in;
}

int main(int argc, char **argv) {
    (void)argc; (void)argv;
    plat_mkdir("ux0:data/touhou123vita");
    log_open(plat_log_path());
    log_printf("arranque: log abierto, plat_init (reloj 500 MHz, vitaGL)...");
    if (plat_init()) { log_printf("ERROR: plat_init"); return 1; }
    log_printf("arranque: plat_init hecho");
    plat_late_init();
    t_load_start = plat_us();
    char info[512];
    plat_info(info, sizeof info);
    log_printf("th123 nativo F2 prueba (" __DATE__ " " __TIME__ ")");
    log_printf("%s", info);
    if (gfx_init(LW, LH)) { log_printf("ERROR: gfx_init"); log_close(); plat_shutdown(); return 1; }
    hud_init();
    const char *dir = plat_data_dir();
    if (t123_resources_open(&bank, dir)) {
        log_printf("ERROR: falta th123a.dat en %s", dir);
        log_close(); plat_shutdown(); return 1;
    }
    log_printf("DAT abiertos en %s: máscara %x (th105a,th105b,th123a,th123b,th123c)", dir, bank.opened);
    snprintf(cache_dir, sizeof cache_dir, "%s/cache", dir);
    plat_mkdir(cache_dir);
    const char *stage = getenv("NT_STAGE") ? getenv("NT_STAGE") : "bg12"; /* torre del reloj: el escenario de las capturas de la recomp */
    if (load_stage(stage) || load_reimu()) { log_printf("salida: falló la carga del escenario o de Reimu"); log_close(); plat_shutdown(); return 1; }
    load_se();
    int ar = plat_audio_start(mix_fill);
    log_printf("audio: %s (%d)", ar >= 0 ? "en marcha" : "ERROR", ar);
    log_printf("carga total %llu ms", (unsigned long long)((plat_us() - t_load_start) / 1000));
    log_set_async(); /* desde aquí el log va por su hilo (un fflush a la SD cuesta 6-10 ms) */
    plat_info(info, sizeof info);
    log_printf("%s", info);

    /* combate de prueba (fase 2): Reimu controlada contra el muñeco de Práctica (Sanae
       quieta), con la simulación de native/src/game/battle.c a 60 pasos por segundo */
    T123Pattern sanae_pat;
    if (t123_resource_pattern(&bank, "data/character/sanae/sanae.pat", &sanae_pat)) {
        log_printf("ERROR: no se pudo leer sanae.pat; salida"); log_close(); plat_shutdown(); return 1;
    }
    /* personajes: 0 Reimu, 1 Sanae. Los gráficos se cargan según la selección (la GPU de la Vita no da para todos) */
    const T123Pattern *pats[2] = {&reimu_pat, &sanae_pat};
    static const char *const names[2] = {"reimu", "sanae"};
    static int acts[2][1100];
    for (int c = 0; c < 2; c++) {
        int n = 0;
        for (int a = 0; a < 900 && n < 1098; a++) if ((a < 700 || a >= 800) && t123_pattern_variant_count(pats[c], a) > 0) acts[c][n++] = a; /* sin 700-799 ni 900+ (no son de combate) */
        acts[c][n] = -1;
    }
    static CharView view[2][2]; /* [personaje][paleta 0/1] */
    /* modo: VS a dos jugadores salvo NT_PRACTICE=1 (Práctica contra Sanae quieta) */
    int practice = getenv("NT_PRACTICE") != NULL;
    int sel_ch[2] = {getenv("NT_P1CH") ? atoi(getenv("NT_P1CH")) & 1 : 0, getenv("NT_P2CH") ? atoi(getenv("NT_P2CH")) & 1 : 0}, sel_ok[2] = {0, 0};
    Fighter p1, p2;
    /* mazos de prueba: Reimu con las cartas ya modeladas; Sanae con su mazo por defecto (habilidades y hechizos
       aún con el modelo genérico) */
    static const uint16_t demo_deck[20] = {100, 100, 101, 101, 102, 103, 1, 1, 200, 200, 201, 204, 206, 208, 208,
                                           209, 209, 204, 200, 201};
    static const uint16_t sanae_deck[20] = {100, 100, 101, 101, 102, 102, 103, 103, 200, 200, 200, 201, 201, 201, 203,
                                            203, 203, 100, 101, 102};
    #define START_ROUND() do {         int c1 = sel_ch[0], c2 = practice ? 1 : sel_ch[1];         fighter_init(&p1, pats[c1], 480.0f, 1); battle_set_char(&p1, c1);         fighter_init(&p2, pats[c2], 800.0f, -1); battle_set_char(&p2, c2);         p1.practice = p2.practice = practice;         battle_set_decks(&p1, &p2, (uint32_t)plat_us(), c1 ? sanae_deck : demo_deck, 20, c2 ? sanae_deck : demo_deck, 20);     } while (0)
    #define ENSURE_VIEWS() do {         int c1 = sel_ch[0], c2 = practice ? 1 : sel_ch[1], need[2][2] = {{0, 0}, {0, 0}};         need[c1][0] = 1; need[c2][c1 == c2 ? 1 : 0] = 1;         for (int c = 0; c < 2; c++) for (int q = 0; q < 2; q++) {             if (!need[c][q] && view[c][q].pat) charview_free(&view[c][q]);             if (need[c][q] && !view[c][q].pat) { uint64_t tv = plat_us();                 charview_load_pal(&view[c][q], &bank, pats[c], names[c], acts[c], cache_dir, q);                 log_printf("gráficos %s paleta %d: %llu ms", names[c], q, (unsigned long long)((plat_us() - tv) / 1000)); }         }     } while (0)
    if (getenv("NT_NOMENU")) ENSURE_VIEWS(); /* con menú, los gráficos se cargan al elegir (antes el menú tardaba ~23 s por cargar Reimu y su paleta 1 sin usarlos) */
    START_ROUND();
    plat_info(info, sizeof info);
    log_printf("%s", info);

    /* el mundo del combate va de x 40 a 1240; el escenario (1400 px) se centra en él. La
       cámara sigue al punto medio de los dos y el suelo queda 10 px sobre el borde inferior. */
    const float world_to_stage = (stage_w - 1280) * 0.5f;
    const float CAM_Y_OFFSET = 145.0f; /* la cámara real enseña más cielo: horizonte del suelo hacia y = 340 (capturas de la recomp) */
    float cam_y = (float)stage_h - LH - CAM_Y_OFFSET;
    const float ground = cam_y + 415.0f; /* pies a 415 de 480 */

    const uint64_t STEP = 16667;
    uint64_t next_report = plat_us() + 1000000, last_frame = plat_us(), acc = 0;
    unsigned frames = 0, steps = 0, frames_total = 0, over_20ms = 0, steps_total = 0;
    uint64_t worst = 0, cpu_sum = 0, cpu_max = 0, swap_sum = 0, sim_sum = 0;
    /* flujo del combate (VS): READY/FIGHT, combate, KO, siguiente ronda; gana quien llega a 2 rondas */
    enum { ST_MENU, ST_SELECT, ST_READY, ST_FIGHT, ST_KO, ST_OVER } st = getenv("NT_NOMENU") ? (practice ? ST_FIGHT : ST_READY) : ST_MENU;
    int menu_sel = 0;
    int st_t = 0, wins[2] = {0, 0}, round_no = 1, ko_winner = -1;
    uint32_t prev_b1 = 0;
    uint32_t buttons = 0, buttons2 = 0;
    const char *shot = getenv("NT_SHOT");
    while (plat_pump2(&buttons, &buttons2)) {
        uint64_t now = plat_us(), dt = now - last_frame;
        last_frame = now;
        if (dt > worst) worst = dt;
        if (dt > 20000) over_20ms++;
        acc += dt;
        if (acc > 4 * STEP) acc = 4 * STEP; /* tras un parón no se recupera más de 4 pasos */
        uint16_t in = to_rep(buttons), in2 = practice ? 0 : to_rep(buttons2);
        if ((!practice && st != ST_FIGHT) || st == ST_MENU || st == ST_SELECT) in = in2 = 0; /* sin control fuera del combate */
        static uint32_t prev_b2;
        uint32_t prev_b1_save = prev_b1, prev_b2_save = prev_b2;
        int pressed = (buttons & ~prev_b1) | (buttons2 & ~prev_b2);
        prev_b1 = buttons; prev_b2 = buttons2;
        int pr1 = buttons & ~prev_b1_save, pr2 = buttons2 & ~prev_b2_save;
        if (st == ST_MENU) {
            if (pressed & (BTN_UP | BTN_DOWN)) menu_sel ^= 1;
            if (pressed & (BTN_A | BTN_START)) { practice = menu_sel == 1; sel_ok[0] = sel_ok[1] = 0; st = ST_SELECT; }
        } else if (st == ST_SELECT) {
            /* selección: cada jugador con izquierda/derecha y A para confirmar (en Práctica, solo el P1) */
            if (!sel_ok[0] && (pr1 & (BTN_LEFT | BTN_RIGHT))) sel_ch[0] ^= 1;
            if (!sel_ok[1] && (pr2 & (BTN_LEFT | BTN_RIGHT))) sel_ch[1] ^= 1;
            if (pr1 & BTN_A) sel_ok[0] = 1;
            if (pr2 & BTN_A) sel_ok[1] = 1;
            if (pr1 & BTN_B) { if (sel_ok[0]) sel_ok[0] = 0; else st = ST_MENU; }
            if (pr2 & BTN_B) sel_ok[1] = 0;
            if (sel_ok[0] && (sel_ok[1] || practice)) {
                gfx_begin_frame(); rect(0, 0, LW, LH, 0x000000ffu); text_center(240, 6, "LOADING", 0xffffffffu); gfx_end_frame(); /* pantalla de carga: la carga tarda unos 10 s por personaje */
                ENSURE_VIEWS();
                START_ROUND();
                wins[0] = wins[1] = 0; round_no = 1; st = practice ? ST_FIGHT : ST_READY; st_t = 0;
                log_printf("combate: %s, P1 %s, P2 %s", practice ? "Práctica" : "VS 2P", names[sel_ch[0]], practice ? "sanae (muñeco)" : names[sel_ch[1]]);
            }
        } else if (pressed & BTN_SELECT && (practice || st == ST_OVER)) { st = ST_MENU; } /* SELECT: volver al menú */
        { static int prev_st = -1; static uint32_t prev_b = 0xffffffffu;
          if ((int)st != prev_st) { log_printf("estado %d (0 menú, 1 selección, 2 listo, 3 combate, 4 KO, 5 fin), menú %d", (int)st, menu_sel); prev_st = (int)st; }
          if (buttons != prev_b) { log_printf("botones 0x%08x (P1) 0x%08x (P2)", (unsigned)buttons, (unsigned)buttons2); prev_b = buttons; } } /* ver si llega la entrada del agente */
        uint64_t ts = plat_us();
        while (acc >= STEP) {
            acc -= STEP;
            steps++;
            steps_total++;
            if (st == ST_MENU || st == ST_SELECT) continue;
            battle_step(&p1, &p2, in, in2);
            for (int k = 0; k < 2; k++) { Fighter *gf = k ? &p2 : &p1; if (gf->graze_fx == 8 && se_graze.pcm) mix_play(&se_graze, 200); if (gf->graze_fx > 0) gf->graze_fx--; } /* graze: sonido 37 al empezar */
            if (practice) continue;
            st_t++;
            if (st == ST_READY && st_t >= 120) { st = ST_FIGHT; st_t = 0; }
            else if (st == ST_FIGHT && (p1.hp <= 0 || p2.hp <= 0)) {
                ko_winner = p1.hp > 0 ? 0 : p2.hp > 0 ? 1 : -1;
                if (ko_winner >= 0) wins[ko_winner]++;
                st = ST_KO; st_t = 0;
            } else if (st == ST_KO && st_t >= 150) {
                if (wins[0] >= 2 || wins[1] >= 2) { st = ST_OVER; st_t = 0; }
                else {
                    /* siguiente ronda: los dos vuelven a su sitio con la vida y el espíritu llenos */
                    START_ROUND();
                    round_no++; st = ST_READY; st_t = 0;
                }
            }
        }
        if (!practice && st == ST_OVER && st_t > 60 && (pressed & (BTN_START | BTN_A))) {
            START_ROUND();
            wins[0] = wins[1] = 0; round_no = 1; st = ST_READY; st_t = 0;
        }
        sim_sum += plat_us() - ts;
        uint64_t t0 = plat_us();
        float mid = (p1.x + p2.x) * 0.5f + world_to_stage;
        float cam_x = mid - LW * 0.5f;
        if (cam_x < 0) cam_x = 0;
        if (cam_x > stage_w - LW) cam_x = (float)(stage_w - LW);
        gfx_begin_frame();
        gfx_sprite(&stage_atlas, -cam_x, -cam_y, (float)stage_atlas.w, (float)stage_atlas.h, 0, 0, 1, 1, 0xffffffffu);
        const Fighter *fs[2] = {&p2, &p1};
        /* en el menú y la selección los gráficos de los personajes aún no están cargados (carga perezosa): no se dibujan */
        const int draw_world = st != ST_MENU && st != ST_SELECT;
        for (int k = 0; draw_world && k < 2; k++) {
            const Fighter *f = fs[k];
            const CharView *v = &view[f->ch][f == &p2 && p1.ch == p2.ch ? 1 : 0];
            charview_draw_rot(v, f->action, f->anim.sequence, f->anim.pose, f->x + world_to_stage - cam_x,
                          ground - f->y - cam_y, f->dir, (float)(f->spin % 360), 86.0f); /* giro de la 77 (+0x12c, pivote +0x10c = 86) */
        }
        for (int k = 0; draw_world && k < 2; k++)
            for (int i = 0; i < MAX_OBJECTS; i++) {
                const BattleObject *o = &fs[k]->objs[i];
                if (!o->alive) continue;
                charview_draw(&view[fs[k]->ch][fs[k] == &p2 && p1.ch == p2.ch ? 1 : 0], o->action, o->action == 801 ? 1 : o->action == 850 || o->action == 853 ? o->cooldown : o->action == 852 ? (o->age < 27 ? 0 : 1) : o->action == 854 ? (o->age < 8 ? 0 : 1) : o->action == 856 ? (o->age < 6 ? 0 : 1) : o->action == 858 && o->ang > 0 ? 1 : 0, o->action == 808 ? (o->age / 3) % 4 : 0,
                              o->x + world_to_stage - cam_x, ground - o->y - cam_y, o->ux < 0 ? -1 : 1);
            }
        for (int k = 0; k < 2; k++) if (fs[k]->graze_fx > 0) { /* destello de graze sobre el personaje */
            float gx = fs[k]->x + world_to_stage - cam_x, gy = ground - fs[k]->y - cam_y - 90.0f;
            float r = 30.0f + 4.0f * (8 - fs[k]->graze_fx);
            rect(gx - r, gy - r, 2 * r, 2 * r, 0xffffff00u | (uint32_t)(fs[k]->graze_fx * 12));
        }
        hud_side(&p1, 0);
        hud_side(&p2, 1);
        if (st == ST_SELECT) {
            rect(0, 0, LW, LH, 0x000000c0u);
            text_center(80, 5, "SELECT", 0xffd040ffu);
            static const char *const up[2] = {"REIMU", "SANAE"};
            for (int k = 0; k < (practice ? 1 : 2); k++) {
                char line[32];
                snprintf(line, sizeof line, "P%d  %s", k + 1, up[sel_ch[k]]);
                text_center(190 + 70.0f * k, 5, line, sel_ok[k] ? 0x60ff60ffu : 0xffffffffu);
            }
            if (practice) text_center(280, 3, "VS SANAE", 0x909090ffu);
        } else if (st == ST_MENU) {
            rect(0, 0, LW, LH, 0x000000a0u);
            text_center(110, 7, "HISOUTENSOKU", 0xffd040ffu);
            text_center(220, 5, menu_sel == 0 ? "> VS 2P" : "  VS 2P", menu_sel == 0 ? 0xffffffffu : 0x909090ffu);
            text_center(280, 5, menu_sel == 1 ? "> PRACTICE" : "  PRACTICE", menu_sel == 1 ? 0xffffffffu : 0x909090ffu);
        } else if (!practice) {
            /* rondas ganadas: dos marcas bajo cada barra de vida */
            for (int k = 0; k < 2; k++) {
                rect(20 + 14.0f * k, 88, 10, 10, wins[0] > k ? 0xffd040ffu : 0x00000080u);
                rect(LW - 30 - 14.0f * k, 88, 10, 10, wins[1] > k ? 0xffd040ffu : 0x00000080u);
            }
            (void)round_no;
            if (st == ST_READY) text_center(200, 6, st_t < 70 ? (round_no == 1 ? "ROUND 1" : round_no == 2 ? "ROUND 2" : "ROUND 3") : "FIGHT!", 0xffffffffu);
            else if (st == ST_KO) text_center(200, 8, ko_winner < 0 ? "DRAW" : "K O", 0xff4040ffu);
            else if (st == ST_OVER) {
                text_center(180, 7, wins[0] >= 2 ? "P1 WINS" : "P2 WINS", 0xffd040ffu);
                if ((st_t / 30) % 2) text_center(260, 3, "PRESS START", 0xffffffffu);
            }
        }
        uint64_t t1 = plat_us();
        if (shot && frames_total == 300) { gfx_flush(); write_shot(shot); }
        gfx_end_frame();
        uint64_t t2 = plat_us();
        cpu_sum += t1 - t0;
        if (t1 - t0 > cpu_max) cpu_max = t1 - t0;
        swap_sum += t2 - t1;
        frames++;
        frames_total++;
        if (now >= next_report) {
            GfxStats gs;
            gfx_stats(&gs);
            {   /* qué limita (regla del usuario): la simulación y el dibujo van en el núcleo 0; el swap espera a la GPU o al vblank */
                double simm = sim_sum / 1000.0 / frames, cpum = cpu_sum / 1000.0 / frames, swm = swap_sum / 1000.0 / frames;
                const char *tag = (worst > 1000000 && cpu_max > 200000) ? "[CARGA]" : worst > 1000000 ? "[SUSPENDIDO]" : frames >= 59 ? "[OK]" : (simm + cpum > 14.0) ? "[CPU-bound]" : (swm > 8.0) ? "[GPU-bound]" : "[CPU-bound]";
                log_printf("%s fps %u: núcleo 0 hace simulación %.2f ms + dibujo %.2f ms; swap %.2f ms", tag, frames, simm, cpum, swm);
                { char inf[400]; plat_info(inf, sizeof inf); log_printf("%s", inf); } /* reloj real y memoria en cada resumen */
            }
            log_printf("fps %u, pasos %u, peor intervalo %.1f ms, >20 ms: %u, simulación %.3f ms/fotograma, dibujo cpu %.2f ms "
                       "media / %.2f max, swap %.2f ms, draws %u, sprites %u | P1 acción %d x %.1f | P2 acción %d vida %d",
                       frames, steps, worst / 1000.0, over_20ms, sim_sum / 1000.0 / frames, cpu_sum / 1000.0 / frames,
                       cpu_max / 1000.0, swap_sum / 1000.0 / frames, gs.draws, gs.sprites, p1.action, p1.x, p2.action, p2.hp);
            frames = steps = over_20ms = 0;
            worst = cpu_sum = cpu_max = swap_sum = sim_sum = 0;
            next_report += 1000000;
            if (now > next_report) next_report = now + 1000000;
        }
        if (getenv("NT_FRAMES") && frames_total >= (unsigned)atoi(getenv("NT_FRAMES"))) break;
    }
    (void)steps_total;
    log_printf("salida tras %u fotogramas", frames_total);
    plat_audio_stop();
    log_printf("salida: fin del bucle principal (plat_pump2 pidió salir o NT_FRAMES)");
    log_close();
    plat_shutdown();
    return 0;
}

#ifdef __vita__
static void write_shot(const char *path) { (void)path; }
#else
#include <SDL2/SDL_opengl.h>
/* captura BMP del búfer trasero (solo PC, para revisar la escena sin mirar la ventana) */
static void write_shot(const char *path) {
    gfx_flush();
    int w = plat_screen_w, h = plat_screen_h;
    unsigned char *px = malloc((size_t)w * h * 3);
    if (!px) return;
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_BGR, GL_UNSIGNED_BYTE, px);
    FILE *f = fopen(path, "wb");
    if (f) {
        int row = (w * 3 + 3) & ~3;
        unsigned size = 54u + (unsigned)(row * h);
        unsigned char hd[54] = {'B', 'M'};
        hd[2] = (unsigned char)size; hd[3] = (unsigned char)(size >> 8); hd[4] = (unsigned char)(size >> 16);
        hd[10] = 54; hd[14] = 40;
        hd[18] = (unsigned char)w; hd[19] = (unsigned char)(w >> 8);
        hd[22] = (unsigned char)h; hd[23] = (unsigned char)(h >> 8);
        hd[26] = 1; hd[28] = 24;
        fwrite(hd, 1, 54, f);
        unsigned char pad[4] = {0};
        for (int y = 0; y < h; y++) { fwrite(px + (size_t)y * w * 3, 1, (size_t)w * 3, f); fwrite(pad, 1, (size_t)(row - w * 3), f); }
        fclose(f);
    }
    free(px);
}
#endif
