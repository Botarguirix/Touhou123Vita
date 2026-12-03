#include <math.h>
/* sim: simulación nativa del jugador 1 (Reimu) y traza en el formato de la recomp.
 *
 *   sim <carpeta-dat> <replay.rep> <salida.tsv> [pasos]
 *       entradas del .rep. Alineación medida (docs/NATIVE_F2.md): en el round 1, la
 *       palabra i del .rep se lee en el paso i + 61 (los 61 primeros son la presentación).
 *   sim --keys <traza-recomp.tsv> <salida.tsv>
 *       entradas tomadas de la columna p1.keys de una traza (modo Práctica, sin .rep).
 *       Los DAT se buscan en NT_DATA o en original/. */
#include "../src/game/battle.h"
#include "../src/game/replay.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { INTRO_STEPS = 61 };

static int load_reimu(const char *dir, T123Resources *bank, T123Pattern *pat) {
    if (t123_resources_open(bank, dir)) { fprintf(stderr, "no hay DAT en %s\n", dir); return -1; }
    const char *ch = getenv("NT_P1CHAR") ? getenv("NT_P1CHAR") : "reimu"; /* personaje del P1 (reimu, sanae) */
    char pp[128]; snprintf(pp, sizeof pp, "data/character/%s/%s.pat", ch, ch);
    if (t123_resource_pattern(bank, pp, pat)) { fprintf(stderr, "%s\n", pp); return -1; }
    return 0;
}

typedef struct { float x, y, vx, vy; int action, seq, pose, hp; int nobj; PuppetObject obj[64]; int w1, w2; } P2State;
static P2State *p2_states;
static uint16_t trace_deck[2][20];
static int trace_deck_n[2] = {-1, -1};
static uint16_t *keys_from_trace(const char *path, unsigned *count) {
    FILE *f = fopen(path, "r");
    if (!f) return NULL;
    static char line[8192];
    int col = -1;
    unsigned cap = 1u << 18, n = 0;
    uint16_t *out = malloc(cap * sizeof *out);
    p2_states = calloc(cap, sizeof *p2_states);
    int c2[9] = {-1, -1, -1, -1, -1, -1, -1, -1, -1}, cw = -1;
    while (out && fgets(line, sizeof line, f)) {
        if (line[0] == '#') {
            /* "# deck pN frame 0 mt=I n=S: ids" de la recomp: orden inicial del mazo */
            int pl, fr, ns, off = 0;
            char *c = strstr(line, "n=");
            if (sscanf(line, "# deck p%d frame %d", &pl, &fr) == 2 && fr == 0 && pl >= 1 && pl <= 2 && c &&
                sscanf(c, "n=%d:%n", &ns, &off) == 1 && trace_deck_n[pl - 1] < 0) {
                int k = 0, v, used;
                for (char *q = c + off; k < ns && k < 20 && sscanf(q, " %d%n", &v, &used) == 1; q += used + (q[used] == ',')) trace_deck[pl - 1][k++] = (uint16_t)v;
                trace_deck_n[pl - 1] = k;
            }
            continue;
        }
        char *cells[64];
        int nc = 0;
        /* separa por tabuladores conservando las celdas vacías (p1.objs suele estarlo) */
        for (char *q = line; nc < 64; ) {
            cells[nc++] = q;
            while (*q && *q != '\t' && *q != '\r' && *q != '\n') q++;
            if (*q != '\t') { *q = 0; break; }
            *q++ = 0;
        }
        if (col < 0) {
            static const char *names[9] = {"p2.x", "p2.y", "p2.vx", "p2.vy", "p2.action", "p2.seq", "p2.pose", "p2.hp", "p2.objs"};
            for (int i = 0; i < nc; i++) {
                if (!strcmp(cells[i], "p1.keys")) col = i;
                if (!strcmp(cells[i], "weather")) cw = i;
                for (int q = 0; q < 9; q++) if (!strcmp(cells[i], names[q])) c2[q] = i;
            }
            if (col < 0) { fprintf(stderr, "%s: falta la columna p1.keys\n", path); free(out); fclose(f); return NULL; }
            continue;
        }
        if (col >= nc || n == cap) break;
        int k[8] = {0};
        sscanf(cells[col], "%d,%d,%d,%d,%d,%d,%d,%d", &k[0], &k[1], &k[2], &k[3], &k[4], &k[5], &k[6], &k[7]);
        unsigned w = (k[1] < 0 ? REP_UP : 0) | (k[1] > 0 ? REP_DOWN : 0) | (k[0] < 0 ? REP_LEFT : 0) | (k[0] > 0 ? REP_RIGHT : 0);
        for (int i = 0; i < 6; i++) if (k[2 + i] > 0) w |= REP_A << i;
        if (cw >= 0 && cw < nc) { char *w = strchr(cells[cw], ';'); if (w) sscanf(w, ";%d;%d", &p2_states[n].w1, &p2_states[n].w2); }
        if (c2[0] >= 0 && c2[7] >= 0 && c2[7] < nc) {
            P2State *ps = &p2_states[n];
            ps->x = (float)atof(cells[c2[0]]); ps->y = (float)atof(cells[c2[1]]);
            ps->vx = (float)atof(cells[c2[2]]); ps->vy = (float)atof(cells[c2[3]]);
            ps->action = atoi(cells[c2[4]]); ps->seq = atoi(cells[c2[5]]); ps->pose = atoi(cells[c2[6]]); ps->hp = atoi(cells[c2[7]]);
            if (c2[8] >= 0 && c2[8] < nc) {
                /* "acción:seq:pose:x:y:vx:vy;..." (los 99x son decorados de escenario, sin caja) */
                for (char *tok = cells[c2[8]]; *tok && ps->nobj < 64; ) {
                    PuppetObject *po = &ps->obj[ps->nobj];
                    int a0 = 0, sq = 0, pz = 0; float ox = 0, oy = 0, ovx = 0, ovy = 0; int used = 0;
                    if (sscanf(tok, "%d:%d:%d:%f:%f:%f:%f%n", &a0, &sq, &pz, &ox, &oy, &ovx, &ovy, &used) >= 5 && a0 < 990) {
                        po->action = a0; po->seq = sq; po->pose = pz; po->x = ox; po->y = oy; po->vx = ovx; po->vy = ovy; ps->nobj++;
                    }
                    char *semi = strchr(tok, ';');
                    if (!semi) break;
                    tok = semi + 1;
                }
            }
        }
        out[n++] = (uint16_t)w;
    }
    fclose(f);
    *count = n;
    return out;
}

static uint8_t *read_file(const char *path, size_t *size) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc((size_t)n);
    if (b && fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); b = NULL; }
    fclose(f);
    *size = (size_t)n;
    return b;
}

/* aleatorios del hechizo 603 de Sanae sacados de la traza: vx de cada 853 al nacer (vy 17) y secuencia de su explosión */
static int rq[4][512], rn[4], ri[4];
static void rand_from_trace(const char *path) {
    FILE *f = fopen(path, "r"); if (!f) return;
    static char line[1 << 16];
    int prevk[64]; int npk = 0; float pdx[64], pdy[64]; int npd = 0;
    while (fgets(line, sizeof line, f)) {
        if (line[0] < '0' || line[0] > '9') continue;
        char *c = line; for (int k = 0; k < 11 && c; k++) { c = strchr(c, '\t'); if (c) c++; }
        if (!c) continue;
        char *e = strchr(c, '\t'); if (e) *e = 0;
        int curk[64], nck = 0; float cdx[64], cdy[64]; int ncd = 0;
        for (char *t = strtok(c, ";"); t; t = strtok(NULL, ";")) {
            int a, sq, ps; float x, y, vx, vy;
            if (sscanf(t, "%d:%d:%d:%f:%f:%f:%f", &a, &sq, &ps, &x, &y, &vx, &vy) != 7 || a != 853) continue;
            if (sq == 0 && fabsf(vy - 17.0f) < 1e-3f && rn[0] < 256) rq[0][rn[0]++] = (int)lroundf(fabsf(vx) * 10.0f) - 20;
            if (sq == 14 && (vx != 0 || vy != 0)) {
                int old = 0;
                for (int k = 0; k < npd; k++) if (fabsf(pdx[k] - (x - vx)) < 0.05f && fabsf(pdy[k] - (y - vy)) < 0.05f) old = 1;
                if (!old && rn[3] < 512) rq[3][rn[3]++] = 1000 + (int)lroundf(atan2f(vy, vx) * 57.29577951308232f);
                if (ncd < 64) { cdx[ncd] = x; cdy[ncd] = y; ncd++; }
            }
            if (sq == 5 || sq == 6 || sq == 7 || sq == 16) {
                int key = sq * 100000 + (int)lroundf(x), seen = 0;
                for (int k = 0; k < npk; k++) if (prevk[k] == key) seen = 1;
                if (!seen && y < -4.0f && rn[1] < 256) rq[1][rn[1]++] = sq == 5 ? 0 : sq == 6 ? 5 : sq == 7 ? 8 : 9;
                if (nck < 64) curk[nck++] = key;
            }
        }
        memcpy(prevk, curk, sizeof(int) * nck); npk = nck;
        memcpy(pdx, cdx, sizeof(float) * ncd); memcpy(pdy, cdy, sizeof(float) * ncd); npd = ncd;
    }
    fclose(f);
}
static int trace_rand(int kind, int n) { (void)n; return ri[kind] < rn[kind] ? rq[kind][ri[kind]++] : -1; }

int main(int argc, char **argv) {
    T123Resources bank;
    T123Pattern pat;
    uint16_t *inputs;
    unsigned steps;
    Replay rep;
    int have_rep = 0;
    if (argc == 4 && !strcmp(argv[1], "--keys")) {
        if (load_reimu(getenv("NT_DATA") ? getenv("NT_DATA") : "original", &bank, &pat)) return 1;
        inputs = keys_from_trace(argv[2], &steps);
        rand_from_trace(argv[2]); battle_rand_hook = trace_rand;
        if (!inputs) { fprintf(stderr, "no se pudo leer %s\n", argv[2]); return 1; }
    } else if (argc >= 4) {
        if (load_reimu(argv[1], &bank, &pat)) return 1;
        size_t n;
        uint8_t *b = read_file(argv[2], &n);
        have_rep = 1;
        if (!b || replay_parse(&rep, b, n)) { fprintf(stderr, "replay no válido: %s\n", argv[2]); return 1; }
        if (rep.player[0].character != 0) { fprintf(stderr, "por ahora solo Reimu como jugador 1\n"); return 1; }
        steps = argc > 4 ? (unsigned)atoi(argv[4]) : rep.input_count + INTRO_STEPS;
        inputs = calloc(steps ? steps : 1, sizeof *inputs);
        for (unsigned s = INTRO_STEPS; s < steps; s++) inputs[s] = replay_input(&rep, s - INTRO_STEPS);
    } else {
        fprintf(stderr, "uso: sim carpeta-dat replay.rep salida.tsv [pasos]\n     sim --keys traza.tsv salida.tsv\n");
        return 2;
    }
    FILE *out = fopen(argv[3], "w");
    if (!out) { perror(argv[3]); return 1; }
    /* jugador 2: Sanae quieta (el muñeco de Práctica y el rival por defecto de VS Com) */
    T123Pattern pat2;
    if (t123_resource_pattern(&bank, "data/character/sanae/sanae.pat", &pat2)) { fprintf(stderr, "sanae.pat\n"); return 1; }
    Fighter p1, p2;
    fighter_init(&p1, &pat, 480.0f, 1);
    fighter_init(&p2, &pat2, 800.0f, -1);
    if (getenv("NT_P1CHAR") && !strcmp(getenv("NT_P1CHAR"), "sanae")) battle_set_char(&p1, 1);
    battle_set_char(&p2, 1);
    p2.hp = 10000;
    for (int k = 0; k < 2; k++) if (trace_deck_n[k] >= 0) battle_set_deck_order(k ? &p2 : &p1, trace_deck[k], trace_deck_n[k]);
    if (have_rep) battle_set_decks(&p1, &p2, rep.seed, rep.player[0].deck, rep.player[0].deck_count, rep.player[1].deck, rep.player[1].deck_count);
    p1.practice = p2.practice = argc == 4 && !strcmp(argv[1], "--keys") && !getenv("NT_VS");
    int puppet = getenv("NT_PUPPET") && p2_states;
    trace_header(out);
    for (unsigned s = 0; s < steps; s++) {
        if (puppet && s > 0) {
            /* el rival se toma de la traza: el estado del paso s se aplica cuando el original lo actualiza */
            const P2State *q = &p2_states[s];
            PuppetPending pp = {1, q->action, q->seq, q->pose, q->hp, q->nobj, q->x, q->y, q->vx, q->vy, {{0}}};
            /* NT_OBJNEXT: los objetos del rival con las posiciones de la fila siguiente (los volcados de wdeck_vs2 van un paso por delante) */
            const P2State *qo = getenv("NT_OBJNEXT") && s + 1 < steps ? &p2_states[s + 1] : q;
            pp.nobj = 0;
            for (int k = 0; k < q->nobj; k++) if (qo == q || q->obj[k].action != 800) pp.obj[pp.nobj++] = q->obj[k];
            if (qo != q) for (int k = 0; k < qo->nobj && pp.nobj < 32; k++) if (qo->obj[k].action == 800) pp.obj[pp.nobj++] = qo->obj[k];
            battle_puppet_queue(&p2, &pp);
        }
        if (s > 0) { p1.weather = p2_states[s - 1].w1; p2.weather = p2_states[s - 1].w2; } /* clima (+0x52c) del paso anterior, de la traza */
        battle_step(&p1, &p2, inputs[s], 0); /* la recomp traza tras el update */
        trace_row(out, s, &p1, &p2);
    }
    fclose(out);
    return 0;
}
