#include <fenv.h>
#include <stdlib.h>



/* Modelo escrito a partir de las trazas de la recomp (artifacts/oracle/), no del
 * desensamblado. Cada regla lleva el paso de la traza que la justifica en
 * docs/NATIVE_F2.md. Cubierto: reposo, caminar, agacharse, saltos, 5A/f.5A/2A/6A/j.A,
 * 5B/5C (sin proyectiles), empuje, impactos cuerpo a cuerpo, cadena de A y reacciones
 * 50/57 del rival. */
#include "battle.h"
#include "replay.h"

#include <string.h>

enum {
    ACT_STAND = 0, ACT_CROUCH = 1, ACT_CROUCHED = 2, ACT_STAND_UP = 3, ACT_WALK_F = 4, ACT_WALK_B = 5,
    ACT_JUMP_UP = 6, ACT_JUMP_F = 7, ACT_JUMP_B = 8, ACT_LAND = 10,
    ACT_DASH = 200, ACT_BACKDASH = 201, ACT_DASH_STOP = 204, ACT_FALL = 9, ACT_HJUMP = 208, ACT_HJUMP_D = 209,
    ACT_FLY = 214,
    ACT_HIT_LIGHT = 50, ACT_HIT_BULLET = 51, ACT_HIT_HEAVY = 52, ACT_HIT_MID = 57, ACT_HIT_HOMING = 58, ACT_LAUNCHED = 74, ACT_WALL = 78, ACT_DOWN = 97, ACT_LYING = 98, ACT_WAKE = 199,
    ACT_5A = 300, ACT_F5A = 301, ACT_6A = 302, ACT_2A = 303, ACT_J5A = 306,
    ACT_5AA = 320, ACT_5AAA = 321, ACT_5AAAA = 322, ACT_5B = 400, ACT_5C = 410, ACT_3A = 304, ACT_66A = 305, ACT_J6A = 307, ACT_J2A = 308, ACT_J8A = 309,
    ACT_6B = 401, ACT_2B = 402, ACT_J5B = 404, ACT_2C = 412, ACT_J5C = 414, OBJ_AMULET = 800, OBJ_HOMING = 801, OBJ_WAVE = 807, OBJ_PILLAR = 808, OBJ_SEAL = 815, OBJ_AMULET2 = 810, OBJ_ORB = 858, OBJ_STAR = 850, OBJ_ORB2 = 853, OBJ_YY = 852, OBJ_PILLAR2 = 856, OBJ_BARRIER = 854, OBJ_SEAL2 = 869, OBJ_FIELD = 859,
};
/* Reimu, medidos en practice_basico.tsv */
enum { DASH_WINDOW = 15 };
static const float A_NEAR_DIST = 125.0f, WALK_SPEED = 4.5f, JUMP_VY = 15.0f, JUMP_VX = 4.0f, GRAVITY = 0.55f;
/* parámetros por personaje (Fighter.ch: 0 Reimu, 1 Sanae), medidos con las trazas reimu_* y sanae_* */
typedef struct { float walk_f, walk_b, jump_vy, jump_g, jump_vx, dash_v0, dash_min, dash_stop; } CharParams;
static const CharParams CHARP[2] = {
    {4.5f, 4.5f, 15.0f, 0.55f, 4.0f, 15.5f, 8.0f, 0.75f},
    {6.0f, 5.0f, 14.0f, 0.5f, 5.0f, 10.0f, 10.0f, 0.5f}, /* sanae_basico: andar 6/5; salto vy 14, g 0,5, vx 5; sanae_dash: dash 10 fijo, para frenando 0,5 */
};
#define CP(f) (&CHARP[(f)->ch])
void battle_set_char(Fighter *f, int ch) { f->ch = ch; }
/* aleatorios del hechizo 603 de Sanae: el simulador puede darlos desde la traza (el original los saca del MT global, que
   también gastan los efectos, así que no se pueden reproducir) */
int (*battle_rand_hook)(int kind, int n);
#include "rng.h"
static int game_rand(int kind, int n) {
    if (battle_rand_hook) { int v = battle_rand_hook(kind, n); if (v >= 0) return v; }
    return (int)rng_below((uint32_t)n);
}
/* impulsos de los normales de Sanae en el suelo: (acción, pose, velocidad, frenada por paso) */
typedef struct { int action, pose; float v, decel; } SanaeImp;
static const SanaeImp SANAE_IMP[] = {
    {301, 1, 10.0f, 1.5f}, /* 5A lejano (sanae_basico 850) */
    {303, 3, 7.5f, 0.75f}, /* 2A (sanae_basico 985) */
    {302, 4, 10.0f, 1.25f}, /* 6A (sanae_basico 1089) */
    {304, 4, 12.0f, 0.6f}, /* 3A (sanae_normales 285) */
    {321, 4, 10.0f, 0.5f}, /* 5AAA (sanae_603 360) */
    {322, 4, 25.0f, 1.5f}, /* 5AAAA (sanae_603 388) */
    {320, 99, 0.0f, 0.0f}, /* 5AA: sin impulso (sanae_603 442) */
};
static const SanaeImp *sanae_imp(int action) {
    for (unsigned i = 0; i < sizeof SANAE_IMP / sizeof SANAE_IMP[0]; i++) if (SANAE_IMP[i].action == action) return &SANAE_IMP[i];
    return NULL;
}

static void set_action(Fighter *f, int action) {
    f->spin = 0; /* el golpe (0047ab84) borra el giro +0x12c */
    /* el bloqueo del medidor dura hasta 120 pasos después de acabar el hechizo (hechizos, hechizos2 y hechizos4:
       600, 601, 606; solo con esa regla cuadran los tres) */
    if (f->action >= 600 && f->action < 690 && !(action >= 600 && action < 690) && f->gauge_lock > 0) f->gauge_lock = 120;
    f->action = action;
    f->card_boost = 0; /* quien lanza con carta lo vuelve a fijar justo después */
    int n = t123_pattern_sequences(f->pat, action, f->seqs, 16);
    f->seq_count = n > 0 ? (unsigned)n : 0;
    if (f->seq_count) t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 0);
    else memset(&f->anim, 0, sizeof f->anim);
    f->hit_pose = -1;
    f->move_hits = 0;
    f->hit_landed = 0;
    f->chain_buffered = 0;
}

#include "rng.h"
#include <math.h>
/* 0x435c70: 100 veces i = rand(tamaño); saca el elemento i y lo mete por delante
   (verificado con el orden completo del mazo en la traza de deck_vs: 20/20 los dos) */
static void shuffle(Fighter *f, const uint16_t *d, int n) {
    if (n > 20) n = 20;
    for (int i = 0; i < n; i++) f->deck[i] = d[i];
    f->deck_left = n;
    for (int t = 0; n && t < 100; t++) {
        int i = (int)rng_below((uint32_t)n), x = f->deck[i];
        for (int j = i; j > 0; j--) f->deck[j] = f->deck[j - 1];
        f->deck[0] = x;
    }
}
void battle_set_deck_order(Fighter *f, const uint16_t *d, int n) {
    if (n > 20) n = 20;
    for (int i = 0; i < n; i++) f->deck[i] = d[i];
    f->deck_left = n;
}
void battle_puppet_state(Fighter *f, float x, float y, float vx, float vy, int action, int seq, int pose, int hp, const Fighter *opp) {
    f->puppet = 1;
    if (action != f->action) {
        int old_dir = f->dir;
        set_action(f, action);
        /* orientación: hacia el rival al empezar el movimiento (no cambia durante él) */
        f->dir = opp && opp->x < x ? -1 : 1;
        (void)old_dir;
    }
    if (f->seq_count && (unsigned)seq < f->seq_count) {
        if (f->anim.sequence != (uint16_t)seq) t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, (uint16_t)seq);
        f->anim.pose = (uint16_t)pose;
    }
    f->prev_x = f->x;
    f->x = x; f->y = y; f->vx = vx; f->vy = vy; f->hp = hp;
    f->hitstop = 0;
    if (action == 0 || action == 4 || action == 5) f->dir = opp && opp->x < x ? -1 : 1;
}

void battle_puppet_objects(Fighter *f, const PuppetObject *list, int n) {
    int used[MAX_OBJECTS] = {0};
    BattleObject fresh[MAX_OBJECTS];
    int m = 0;
    for (int k = 0; k < n && m < MAX_OBJECTS; k++) {
        const PuppetObject *q = &list[k];
        int best = -1, d0 = 0;
        float bd = 1e9f;
        for (int i = 0; i < MAX_OBJECTS; i++) {
            const BattleObject *o = &f->objs[i];
            if (!o->alive || used[i] || o->action != q->action || (o->pseq != q->seq && !(q->action == 800 && !getenv("NT_OLDBOX") && o->pseq == 0 && q->seq == 3)) || (q->action == 800 && !getenv("NT_OLDBOX") && ((o->ux == 0 && o->uy == 0) != (q->vx == 0 && q->vy == 0)))) continue;
            if (q->action == 800 && !getenv("NT_OLDBOX") && !getenv("NT_NOVMATCH") && (q->vx != 0 || q->vy != 0) && (fabsf(o->ux - q->vx) > 0.01f || fabsf(o->uy - q->vy) > 0.01f)) continue; /* las 800 en movimiento mantienen la velocidad (deck_vs 2535) */
            if (o->pseq != q->seq) d0 = 1; else d0 = 0;
            float d = fabsf(o->x - q->x) + fabsf(o->y - q->y) + d0 * 1000.0f;
            if (q->action == 800 && !getenv("NT_NOVMATCH") && (o->ux != 0 || o->uy != 0)) {
                /* posición prevista: la anterior más la velocidad (x con cualquiera de los dos sentidos); dos balas con la misma velocidad en deck_vs 2535 */
                float e1 = fabsf(o->x + o->ux - q->x), e2 = fabsf(o->x - o->ux - q->x);
                float dp = (e1 < e2 ? e1 : e2) + fabsf(o->y + o->uy - q->y);
                if (dp < 2.0f) d = dp + d0 * 1000.0f; else if (d0 == 0) d += 50.0f;
            }
            if (d < bd && d < 1160.0f && (d0 == 0 || d < 1000.0f + 40.0f) && (d0 || d < 160.0f)) { bd = d; best = i; }
        }
        BattleObject *o = &fresh[m++];
        if (best >= 0) { *o = f->objs[best]; used[best] = 1; o->bx = o->x; o->by = o->y; o->bvx = o->ux; o->bvy = o->uy; o->bseq = o->pseq; o->bpose = o->ppose; o->bvalid = 1; o->page++; }
        else { memset(o, 0, sizeof *o); }
        o->alive = 1; o->action = q->action; o->x = q->x; o->y = q->y; o->pseq = q->seq; o->ppose = q->pose; o->ux = q->vx; o->uy = q->vy;
    }
    memset(f->objs, 0, sizeof f->objs);
    for (int i = 0; i < m; i++) f->objs[i] = fresh[i];
}

void battle_puppet_queue(Fighter *f, const PuppetPending *p) { f->pend = *p; f->puppet = 1; }

void battle_set_decks(Fighter *p1, Fighter *p2, uint32_t seed, const uint16_t *d1, int n1, const uint16_t *d2, int n2) {
    rng_seed(seed);
    shuffle(p1, d1, n1);
    shuffle(p2, d2, n2);
}

void fighter_init(Fighter *f, const T123Pattern *pat, float x, int dir) {
    memset(f, 0, sizeof *f);
    f->pat = pat;
    f->x = x;
    f->dir = dir;
    f->hp = 10000;
    f->spirit = 1000;
    f->combo_rate = 1.0f;
    f->deck_left = 20;
    t123_input_history_reset(&f->hist, 0);
    set_action(f, ACT_STAND);
}

/* contadores de pulsación como en personaje+0x754: crecen mientras se mantiene, 0 al soltar.
   Siguen contando durante el parón por impacto (traza reimu_cerca, pasos 389-392). */
static void update_keys(Fighter *f, uint16_t in) {
    int h = (in & REP_RIGHT) ? 1 : (in & REP_LEFT) ? -1 : 0;
    int v = (in & REP_DOWN) ? 1 : (in & REP_UP) ? -1 : 0;
    f->keys[0] = h ? (f->keys[0] * h > 0 ? f->keys[0] + h : h) : 0;
    f->keys[1] = v ? (f->keys[1] * v > 0 ? f->keys[1] + v : v) : 0;
    static const uint16_t bits[6] = {REP_A, REP_B, REP_C, REP_D, REP_CHANGE, REP_SPELL};
    int others_held = f->keys[2] > 0 || f->keys[3] > 0 || f->keys[4] > 0 || f->keys[5] > 0;
    for (int i = 0; i < 6; i++) {
        /* la tecla de carta no cuenta mientras otro botón de ataque ya estaba pulsado el paso
           anterior (reimu_hechizos2 3734-3735: se queda en 3) */
        if (i == 5 && (in & bits[i]) && others_held) { continue; }
        f->keys[2 + i] = (in & bits[i]) ? f->keys[2 + i] + 1 : 0;
    }
    /* muestra del búfer de mandos (productor 0x46d5d0, docs/INPUT_STATE.md): ejes por signo,
       botones solo en el paso en que se pulsan */
    uint16_t smp = (uint16_t)((f->keys[0] > 0 ? 0x02 : 0) | (f->keys[0] < 0 ? 0x01 : 0) | (f->keys[1] > 0 ? 0x08 : 0) |
                              (f->keys[1] < 0 ? 0x04 : 0));
    for (int i = 0; i < 4; i++) if (f->keys[2 + i] == 1) smp |= (uint16_t)(0x10 << i);
    if (f->keys[6] == 1) smp |= 0x100;
    if (f->keys[7] == 1) smp |= 0x200;
    t123_input_history_push(&f->hist, smp);
}

static int animate(Fighter *f) {
    if (!f->seq_count) return 0;
    return t123_animation_tick(&f->anim, f->seqs, (uint16_t)f->seq_count);
}

static const T123Pose *current_pose(const Fighter *f) {
    const T123Move *m = f->seq_count ? t123_pattern_move(f->pat, f->action, f->anim.sequence) : NULL;
    if (!m || f->anim.pose >= m->sequence.count) return NULL;
    return &m->poses[f->anim.pose];
}

static int is_launched(int a) { return a == ACT_LAUNCHED || (a >= 70 && a <= 79 && a != 74) || a == 74; }
static int is_jump(int a) { return a == ACT_JUMP_UP || a == ACT_JUMP_F || a == ACT_JUMP_B || a == ACT_HJUMP || a == ACT_HJUMP_D; }
static int is_ground_attack(int a) {
    return a == ACT_5A || a == ACT_F5A || a == ACT_6A || a == ACT_2A || a == ACT_5AA || a == ACT_5AAA || a == ACT_5AAAA;
}
static int chain_next(int a) { return a == ACT_5A ? ACT_5AA : a == ACT_5AA ? ACT_5AAA : a == ACT_5AAA ? ACT_5AAAA : 0; }

static void move(Fighter *f) { f->x += f->vx * f->dir; }

static void air_physics_g(Fighter *f, float g) {
    f->vy -= g;
    move(f);
    f->y += f->vy;
    if (f->y < 0) f->y = 0;
}

static void air_physics(Fighter *f) {
    f->vy -= f->grav;
    move(f);
    f->y += f->vy;
    if (f->y < 0) f->y = 0;
}

static void end_combo(Fighter *f);

#include <math.h>
/* Bala de 5B (objeto 800): sale con velocidad 15,2 y acelera 0,2 por paso en línea recta;
   en el mismo paso en que nace ya avanza una vez. Vida máxima 120 pasos (secuencia 0). */
/* medidor de carta (reimu_normales_cards): a 500 se roba una carta y vuelve a 0 (el exceso
   se pierde). Se roba la primera carta de la cola del mazo */
static void add_card_gauge(Fighter *f, int n) {
    if (f->hand_count >= 5 || (f->deck_left <= 0 && getenv("NT_OLDDECK")) || f->gauge_lock > 0) return; /* con el mazo vacío también sube (sanae_603 19063) */
    f->card_gauge += n;
    if (f->card_gauge > 500) f->card_gauge = 500;
}
/* el robo se hace al final del paso del personaje y solo si no estaba congelado: el muñeco
   llega a 500 en el paso 1919 de reimu_usocarta y no roba hasta 1969, al salir del parón */
static void try_draw(Fighter *f) {
    if (f->card_gauge >= 500 && f->hand_count < 5 && f->deck_left <= 0 && !getenv("NT_OLDDECK")) { f->card_gauge = 0; return; } /* mazo vacío: el robo falla y el medidor vuelve a 0 (sanae_603 19374) */
    if (f->card_gauge >= 500 && f->hand_count < 5 && f->deck_left > 0) {
        f->card_gauge = 0;
        f->hand[f->hand_count++] = f->deck[0];
        f->deck_left--;
        for (int i = 0; i < f->deck_left; i++) f->deck[i] = f->deck[i + 1];
    }
}

static float cos_tab(int i);
static void spawn_object(Fighter *f, int action, float deg, float ox, float oy, float speed) {
    /* al disparar suma medidor: amuletos de 5B/6B/j5B +10 cada uno; onda de 2B +30; 5C/j5C
       +50; los dos amuletos de 236 +25 cada uno (normales_cards 335-1959) */
    add_card_gauge(f, action == 800 ? 10 : action == 807 ? 30 : action == 801 ? 50 : action == 810 ? 25 :
                      action == 815 ? 50 : 0);
    for (int i = 0; i < MAX_OBJECTS; i++) if (!f->objs[i].alive) {
        BattleObject *o = &f->objs[i];
        float r = deg * 3.14159265358979f / 180.0f;
        o->alive = 1;
        o->action = action;
        o->ang = deg;
        o->ux = cosf(r) * f->dir;
        o->uy = sinf(r);
        o->x = f->x + ox * f->dir;
        o->y = oy;
        o->speed = speed; /* el primer update ya suma la aceleración */
        o->age = o->hits = o->cooldown = 0;
        o->boost = f->card_boost;
        return;
    }
}
static void update_hit_reaction(Fighter *f) {
    /* traza reimu_cerca: tras el parón, vx sube hacia 0 (50: +3 por paso, 57: +1,5) antes de mover */
    float decel = (f->action == ACT_HIT_MID || f->action == ACT_HIT_HOMING) ? 1.5f : 3.0f;
    f->vx = f->vx + decel > 0 ? 0 : f->vx + decel;
    move(f);
    if (animate(f)) {
        set_action(f, ACT_STAND);
        f->vx = 0;
        end_combo(f); /* reimu_cerca, paso 445 */
    }
}

static void end_combo(Fighter *f) {
    f->combo_rate = 1.0f;
    f->combo_flags = 0;
    f->combo_hits = 0;
    if (f->practice) { f->hp = 10000; if (f->action == ACT_STAND_UP && !f->regen_t) f->spirit = 1000; } /* Práctica: la vida (y el espíritu al levantarse, sanae_603 7097) se rellenan al recuperarse */
}

/* Derribo (reimu_derribo, pasos 329-455). 74 lanzado: secuencia 0, luego 1 (bucle) con
   gravedad 0,8; cuando vy baja de 2 pasa a la 2 sin aplicar gravedad ese paso; la 2 sigue a
   la 3 por animación. El paso en que y llega a 0 sigue en 74; el siguiente es 97. */
static void update_launched(Fighter *f) {
    if (f->action == 77 && !f->hitstop) f->spin -= f->spin ? 30 : 60; /* en la prueba de objetos del rival el giro ya va un paso adelantado */ else if (f->action != 77) f->spin = 0; /* la 77 gira 30° por paso (+0x12c; sanae_hechizos 4228-4230) */
    if (f->wall_hit) {
        /* rebote en la pared (skills 327-357): el paso en que la toca sigue en 74; el siguiente
           pasa a 78 quieto 3 pasos; en la secuencia 1 se da la vuelta y sale con vx -5, vy 3 y
           gravedad 0,5 hasta tocar el suelo */
        f->wall_hit = 0;
        set_action(f, fabsf(f->vx) >= 29.5f ? 76 : ACT_WALL); f->hold_t = 0; if (f->action == 76) f->combo_flags |= 1; /* los golpes siguientes ×0,8 (sanae_603 432) */ /* lanzado muy fuerte (5AAAA de Sanae, vx 30): 76 (sanae_603 398) */
        f->vx = f->vy = 0;
        return;
    }
    if (f->action == 76) {
        /* 76: quieto la seq 0; en la seq 1 se da la vuelta y sale con vx −3, vy 10 y gravedad 0,5 (sanae_603 405) */
        if (f->anim.sequence >= 1 && f->y <= 0 && f->vy < 0) {
            f->land_vy = truncf(f->vy - f->grav) * 100.0f; f->land_vx = truncf(f->vx) * 100.0f;
            set_action(f, ACT_DOWN); f->vx = f->vy = 0; return;
        }
        int seq_before = f->anim.sequence;
        if (seq_before == 0) { if (++f->hold_t < 7) return; f->hold_t = 0; t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 1); } /* 7 pasos quieto */
        else animate(f);
        if (seq_before == 0 && f->anim.sequence == 1) { f->dir = -f->dir; f->vx = -3.0f; f->vy = 10.0f; f->grav = 0.5f; move(f); f->y += f->vy; return; }
        if (f->anim.sequence >= 1) air_physics(f);
        return;
    }
    if (f->action == ACT_WALL) {
        if (f->anim.sequence >= 1 && f->y <= 0 && f->vy < 0) {
            f->land_vy = truncf(f->vy - f->grav) * 100.0f; f->land_vx = truncf(f->vx) * 100.0f; /* como al caer lanzado (0048461e) */
            set_action(f, ACT_DOWN);
            f->vx = f->vy = 0;
            return;
        }
        int seq_before = f->anim.sequence;
        animate(f);
        if (seq_before == 0 && f->anim.sequence == 1) {
            f->dir = -f->dir; f->vx = -5.0f; f->vy = 3.0f; f->grav = 0.5f;
            move(f); f->y += f->vy;
            return;
        }
        if (f->anim.sequence >= 1) air_physics(f);
        return;
    }
    if (f->y <= 0 && f->vy < 0) { /* también lanzado hacia abajo en el suelo (73, skills 1110) */
        /* el original (f_00483f40, 0048461e) guarda (int16) _ftol(vx)·100 y _ftol(vy − gravedad)·100 en +0x7d0/+0x7d2 */
        float g0 = f->action == 72 ? 1.3f : f->action == 71 ? (f->vy <= 0.5f ? 0.5f : 1.0f) : 0.8f;
        f->land_vy = truncf(f->vy - g0) * 100.0f;
        f->land_vx = truncf(f->vx) * 100.0f;
        set_action(f, ACT_DOWN);
        f->vx = f->vy = 0;
        return;
    }
    /* gravedad por reacción: 72 (2B) 1,3; 71 (623C) 1,0; 74/77 0,8 */
    float g = f->action == 72 ? 1.3f : f->action == 71 ? (f->vy <= 0.5f ? 0.5f : 1.0f) : 0.8f; /* 71: 1 al subir, 0,5 al caer */
    if (f->action != ACT_LAUNCHED && f->action != 72 && f->action != 71) { animate(f); f->vy -= g; }
    else if (f->anim.sequence == 1 && f->vy < 1.999f) { /* margen: el x87 deja 2,00001 */
        t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 2);
        if (f->action == 71 && !getenv("NT_OLD71")) { move(f); f->y += f->vy; return; } /* ese paso tampoco pierde vx contra la pared (n607 3289) */
    } else {
        animate(f);
        f->vy -= g;
    }
    /* pegado a la pared, la reacción 71 (y la 72) pierde 1 de vx por paso (hechizos2 4457-4459) */
    if ((f->action == 71 || f->action == 72) && ((f->x >= 1240.0f && f->vx * f->dir > 0) || (f->x <= 40.0f && f->vx * f->dir < 0)))
        f->vx = fabsf(f->vx) <= 1.0f ? 0.0f : f->vx + (f->vx > 0 ? -1.0f : 1.0f); /* sin cruzar el cero (deck_vs 664) */
    move(f);
    f->y += f->vy;
    if (f->y < 0) f->y = 0;
    /* solo la reacción 74 rebota en la pared (skills 327, cerca 1134); la 71 con vx 8 se queda pegada sin rebotar (hechizos2 4456) */
    if ((f->x > 1240.0f || f->x < 40.0f) && f->action == ACT_LAUNCHED) f->wall_hit = 1;
}

/* 97 en el suelo: secuencia 0 quieto (6 pasos); al pasar a la 1, rebote vx -10, vy 7,5 con
   gravedad 2; al tocar el suelo, secuencia 3 quieto (15 pasos); luego 98 (10) y 199 (26),
   y por fin 3 (levantarse), donde la vida de Práctica se rellena. */
static void update_down(Fighter *f) {
    /* clima 15 (+0x52c == 0xf): tumbado pierde 50 por paso, sin bajar de 1 (f_00483f40, caso 004852a0; deck_vs 1098-1107) */
    if (f->action == ACT_LYING && f->weather == 15 && f->hp > 0) f->hp = f->hp > 50 ? f->hp - 50 : 1;
    if (f->action == ACT_DOWN && (f->anim.sequence == 1 || f->anim.sequence == 2)) {
        if (f->y <= 0 && f->vy < 0) {
            f->vx = f->vy = 0;
            f->y = 0;
            t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 3);
            return;
        }
        animate(f);
        f->vy -= 2.0f;
        move(f);
        f->y += f->vy;
        if (f->y < 0) f->y = 0;
        return;
    }
    int seq_before = f->anim.sequence;
    int ended = animate(f);
    if (f->action == ACT_DOWN && seq_before == 0 && f->anim.sequence == 1) {
        /* rebote: vx = mitad del lanzamiento; vy = ceil(|vy al caer|) / 2 (el original
           redondea hacia +infinito) */
        /* rebote (f_00483f40, 0048527e): vx = +0x7d0 · K, vy = −(+0x7d2) · K, con K = 0,005 en double */
        f->vx = (float)((double)f->land_vx * (double)0.005f); /* K es 0,005f guardado como double (vx −5 → −2,49999) */
        f->vy = (float)(-(double)f->land_vy * (double)0.005f);
        move(f);
        f->y += f->vy;
        return;
    }
    if (f->action == ACT_DOWN && seq_before == 3 && f->anim.sequence != 3) set_action(f, ACT_LYING);
    else if (ended && f->action == ACT_DOWN) set_action(f, ACT_LYING);
    else if (ended && f->action == ACT_LYING && f->ko) { f->anim.pose = 0; } /* KO: se queda tumbado */
    else if (ended && f->action == ACT_LYING) { set_action(f, ACT_WAKE); f->combo_rate = 1.0f; f->combo_flags = 0; f->combo_hits = 0; /* el descuento del combo acaba al empezar el despertar (hechizos2 4129: 343 sin descuento) */ }
    else if (ended && f->action == ACT_WAKE) {
        /* con una dirección pulsada al acabar el despertar pasa directo a andar (deck_vs 455) */
        int dirk = f->keys[0] * f->dir;
        set_action(f, dirk > 0 ? ACT_WALK_F : dirk < 0 ? ACT_WALK_B : f->practice ? ACT_STAND_UP : ACT_STAND); /* en VS (sin relleno de Práctica) se levanta directo (deck_vs 746) */
        end_combo(f);
        if (dirk) { f->vx = dirk > 0 ? CP(f)->walk_f : -CP(f)->walk_b; move(f); } /* y ya anda en ese mismo paso */
    }
}

/* usa la primera carta de la mano si se puede; devuelve 1 si empezó el movimiento de la carta */
static int try_use_card(Fighter *f) {
    /* lanzar una habilidad (bit 8, ×0,85) o un hechizo (bit 16, ×0,925) con el rival ya en combo marca el combo
       (f_00487ba0 / f_00487b60, leídos en f_00463f50; n505largo 3351) */
    {
        /* el argumento es la bandera 0x20 (cancelable) de la pose desde la que se lanza (f_004ae670) */
        const T123Pose *cp = current_pose(f);
        int cancel = cp && (cp->flags & 0x20) && f->action >= 300; /* desde un ataque (la pose de pie también lleva 0x20: usocarta 1919) */
        int id = f->hand_count > 0 ? f->hand[0] : 0;
        if (cancel && id >= 100 && id <= 111 && !f->keys[1]) f->atk_bits |= 8;
        if (cancel && id >= 200 && id < 300) f->atk_bits |= 16;
    }
    if (f->hand_count > 0 && f->hand[0] == 1) {
        /* carta de sistema 1 (reimu_hechizos 3504): animación de 61 pasos, acción 694; gasta la
           carta al pulsar. El efecto en sí no se aprecia en Práctica (vida y espíritu llenos) */
        f->card_buf = 0;
        set_action(f, 694);
        f->regen_t = 380; /* efecto: espíritu +10 por paso desde que acaba la secuencia 0 de la animación (21 pasos); dura 379 pasos de efecto contando desde la carta (hechizos3 3702-4082) */
        f->vx = 0;
        f->hand_count--;
        for (int i = 0; i < f->hand_count; i++) f->hand[i] = f->hand[i + 1];
        return 1;
    }
    if (f->hand_count > 0 && f->hand[0] >= 104 && f->hand[0] <= 111) {
        /* cartas 104 a 111 (reimu_alternas): con abajo pulsado sale la animación 690 (59 pasos, sin efecto
           visible en Práctica); si no, la habilidad alternativa: 104 a 107 → 505, 525, 545, 565 y 108 a
           111 → 510, 530, 550, 570 */
        static const int base4[4] = {500, 520, 540, 560};
        int id = f->hand[0];
        f->card_buf = 0;
        int slot = (id - 104) & 3, var = id < 108 ? 1 : 2;
        /* cambiar de variante deja la ranura a nivel 1; repetir la misma la sube (alternas 8046, 505largo 4157) */
        if (f->skill_variant[slot] != var) { f->skill_variant[slot] = var; f->skill_level[slot] = 1; }
        else if (f->skill_level[slot] < 4) f->skill_level[slot]++;
        if (f->keys[1] > 0) set_action(f, 690);
        else { set_action(f, base4[slot] + (id < 108 ? 5 : 10)); f->card_boost = f->skill_level[slot]; }
        f->vx = 0;
        f->dash_t = 0;
        f->hand_count--;
        for (int i = 0; i < f->hand_count; i++) f->hand[i] = f->hand[i + 1];
        return 1;
    }
    if (f->hand_count > 0 && f->hand[0] >= 100 && f->hand[0] <= 103) {
        /* carta de habilidad (reimu_normales_cards 1940): sale su habilidad B y se gasta.
           100 → 236 (500), 101 → 214
           (520), 102 → 421 (540), 103 → 623 (560) (reimu_hechizos2 3071: la 102 sale como 540) */
        static const int base[4] = {500, 520, 540, 560};
        f->card_buf = 0;
        if (f->skill_variant[f->hand[0] - 100] != 0) { f->skill_variant[f->hand[0] - 100] = 0; f->skill_level[f->hand[0] - 100] = 1; }
        else if (f->skill_level[f->hand[0] - 100] < 4) f->skill_level[f->hand[0] - 100]++;
        /* con abajo pulsado también sale la animación 690 y solo sube el nivel (w505largo 3840) */
        if (f->keys[1] > 0) { set_action(f, 690); f->card_boost = 0; }
        else { set_action(f, base[f->hand[0] - 100]); f->card_boost = f->skill_level[f->hand[0] - 100]; }
        f->vx = 0;
        f->dash_t = 0;
        f->hand_count--;
        for (int i = 0; i < f->hand_count; i++) f->hand[i] = f->hand[i + 1];
        return 1;
    }
    if (f->hand_count > 0 && f->hand[0] >= 200 && f->hand[0] < 300) {
        /* carta de hechizo (reimu_usocarta 1779 y 1919): acción 600 + (id - 200). Se necesita
           tener tantas cartas como su coste (4.ª columna de spellcard.cv1) y se gastan al
           llegar a la pose de declaración (flags 0x7000) */
        static const short cost[20] = {2, 5, 0, 0, 2, 0, 4, 3, 1, 2, 4, 0, 0, 0, 3, 0, 0, 0, 0, 5};
        static const short cost_sanae[20] = {2, 2, 4, 2, 3, 5, 3, 4, 0, 0, 5, 0, 0, 0, 0, 0, 0, 0, 0, 0}; /* data/csv/sanae/spellcard.csv */
        int c = (f->ch == 1 ? cost_sanae : cost)[f->hand[0] - 200];
        if (c > 0 && f->hand_count >= c) {
            f->card_buf = 0;
            set_action(f, 600 + f->hand[0] - 200);
            f->vx = 0;
            f->dash_t = 0;
            f->spell_cost = c;
            f->spell_t = 0; f->spell_regk = 0;
            return 1;
        }
    }
    return 0;
}

static void fighter_update(Fighter *f) {
    if (f->just_hit) { f->just_hit = 0; move(f); f->y += f->vy; return; }
    if (is_launched(f->action)) { if (f->untech > 0) f->untech--; update_launched(f); return; }
    if (f->action == ACT_DOWN || f->action == ACT_LYING || f->action == ACT_WAKE) { update_down(f); return; }
    /* en el suelo y en estado neutro, mira al rival (reimu_derribo: tras cruzar por encima) */
    if ((f->action == ACT_STAND || f->action == ACT_STAND_UP || f->action == ACT_WALK_F || f->action == ACT_WALK_B || f->action == ACT_CROUCHED || f->action == ACT_CROUCH) &&
        f->opponent_x != f->x) {
        int want = f->opponent_x > f->x ? 1 : -1;
        if (want != f->dir) f->dir = want;
    }
    int fwd = f->keys[0] * f->dir > 0, back = f->keys[0] * f->dir < 0, down = f->keys[1] > 0, up = f->keys[1] < 0;
    if (f->action >= 150 && f->action <= 157) {
        /* guardia (deck_vs 1572-1597): pose 0 quieta con vx −10; desde la pose 1, vx +0,6 por paso; al acabar, de pie o agachada */
        if (animate(f)) { set_action(f, f->action >= 0x9a ? ACT_CROUCH : ACT_STAND); f->vx = 0; return; }
        if (f->anim.pose >= 1) f->vx += 0.6f;
        move(f);
        return;
    }
    if (f->ch == 1 && f->sg_act != f->action) { f->sg_act = f->action; f->sg_t = 0; }
    if (f->ch == 1) f->sg_t++;
    if (f->ch == 1 && f->action == 542) {
        /* 623 aéreo de Sanae (sanae_skills 2767-2847): flota con la vy de entrada hasta la pose 7 de la seq 0, donde sale
           en horizontal a 12,5; seq 1 quieta en altura; seq 2 baja (vx −0,25, vy −0,5 por paso); seq 3 sigue cayendo; al
           tocar el suelo, seq 4 frenando 0,5 */
        int sq = f->anim.sequence;
        if (sq == 1 && ++f->hold_t >= 20) { t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 2); f->hold_t = 0; move(f); f->y += f->vy; return; }
        if (sq == 3 && f->y <= 0) { t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 4); f->vy = 0; move(f); return; } /* paso de aterrizaje */
        int ended = animate(f);
        if (sq == 0 && f->anim.sequence == 1) f->hold_t = 0;
        if (sq == 3 && f->anim.sequence == 4 && f->y > 0) t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 3); /* la 3 hasta el suelo */
        int cs = f->anim.sequence;
        if (cs == 0 && f->anim.pose == 7 && f->anim.pose_frame == 0) { f->vy = 0; f->vx = 12.5f; f->spirit -= 200; add_card_gauge(f, 50); }
        else if (cs == 2) { f->vx -= 0.25f; f->vy -= 0.5f; }
        else if (cs == 3) f->vy -= 0.5f;
        else if (cs == 4) f->vx = f->vx - 0.5f > 0 ? f->vx - 0.5f : 0;
        move(f); f->y += f->vy;
        if (f->y <= 0 && f->vy < 0) { f->y = 0; if (cs != 3) { f->vy = 0; t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 4); } }
        if (ended) { set_action(f, ACT_STAND); f->vx = f->vy = 0; if (f->practice && !f->regen_t) f->spirit = 1000; }
        return;
    }
    if (f->ch == 1 && f->action == 540) {
        /* 623B de Sanae (sanae_skills 1161-1200): en la pose 7 de la seq 0 sale a 12,5; la seq 1 dura 20 pasos; en la
           seq 2 la velocidad se queda en la mitad y frena 0,5 por paso */
        int sq = f->anim.sequence;
        if (sq == 1 && ++f->hold_t >= 20) { t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 2); f->vx *= 0.5f; f->hold_t = 0; move(f); return; }
        const T123Pose *c0 = current_pose(f);
        int ended = animate(f);
        const T123Pose *c1 = current_pose(f);
        (void)c0; (void)c1;
        if (sq == 0 && f->anim.sequence == 1) f->hold_t = 0;
        if (f->anim.sequence == 0 && f->anim.pose == 7 && f->anim.pose_frame == 0) { f->vx = 12.5f; f->spirit -= 200; add_card_gauge(f, 50); } /* coste al arrancar (sanae_skills 1167) */
        else if (f->anim.sequence == 2) f->vx = f->vx - 0.5f > 0 ? f->vx - 0.5f : 0;
        if (ended) { set_action(f, ACT_STAND); f->vx = 0; if (f->practice && !f->regen_t) f->spirit = 1000; return; }
        move(f);
        return;
    }
    if (f->ch == 1 && (f->action == 400 || f->action == 401 || f->action == 402 || f->action == 404)) {
        /* 5B y 2B de Sanae: seq 0 → 2 → 3 (la 1 es la carga). Una bala 800 por paso en una elipse; al entrar en la
           seq 3 salen todas a 15 y se pagan 200 de espíritu y 30 de medidor.
           5B (sanae_basico 1325-1376): 8 balas, centro (x − 200·dir, 110), semiejes 50 × 100, ángulos 0, −45, …;
             salen con ángulo −4°·sen(θ) sobre la horizontal.
           2B (sanae_normales 581-612): 10 balas, centro (x, 20), semiejes 150 × 25, ángulos 0, −36, …;
             salen hacia arriba inclinadas 6°·cos(θ). */
        int b2 = f->action == 402, n = b2 ? 10 : 8, step = b2 ? -36 : -45, air = f->action == 404;
        int sq = f->anim.sequence;
        float y_prev = f->y;
        int ended = animate(f);
        if (air) {
            /* j5B (sanae_skills 1967-2018): flota con la vy de entrada hasta la pose 3 de la seq 3; después, gravedad 0,5 */
            if (f->anim.sequence == 3 && (f->anim.pose > 3 || (f->anim.pose == 3 && f->anim.pose_frame > 0))) f->vy -= 0.5f;
            f->y += f->vy;
        }
        if (sq == 0 && f->anim.sequence == 1) t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 2);
        if (f->sg_t >= 1 && f->sg_t <= n) {
            int t = step * (f->sg_t - 1);
            for (int i = 0; i < MAX_OBJECTS; i++) if (!f->objs[i].alive) {
                BattleObject *o = &f->objs[i];
                memset(o, 0, sizeof *o);
                o->alive = 1; o->action = 800; o->pseq = 0;
                o->x = f->x + ((b2 ? 0.0f : -200.0f) + (b2 ? 150.0f : 50.0f) * cos_tab(10 * t)) * f->dir;
                o->y = (b2 ? 20.0f : 110.0f + (air ? y_prev : 0.0f)) + (b2 ? 25.0f : 100.0f) * cos_tab(10 * t - 900);
                o->ang = (float)t; o->cooldown = b2;
                if (f->action == 401) {
                    /* 6B (sanae_normales 732-747): la elipse 50 × 100 de centro (x, 350) girada, para cada bala, su ángulo
                       de salida φ = −45° − 4°·sen(θ); salen a 15 con ese ángulo */
                    int phi = -450 + (int)floorf((-40.0f * cos_tab(10 * t - 900)) + 0.5f);
                    float lx = 50.0f * cos_tab(10 * t), ly = 100.0f * cos_tab(10 * t - 900);
                    float cph = cos_tab(phi), sph = cos_tab(phi - 900);
                    o->x = f->x + (lx * cph - ly * sph) * f->dir;
                    o->y = 350.0f + lx * sph + ly * cph;
                    o->cooldown = 2;
                }
                break;
            }
        }
        if (sq == 2 && f->anim.sequence == 3) {
            f->spirit -= 200; add_card_gauge(f, 30);
            for (int i = 0; i < MAX_OBJECTS; i++) {
                BattleObject *o = &f->objs[i];
                if (!o->alive || o->action != 800 || o->speed != 0) continue;
                o->speed = 15.0f;
                if (o->cooldown == 2) { /* 6B */
                    int phi = -450 + (int)floorf((-40.0f * cos_tab(10 * (int)o->ang - 900)) + 0.5f);
                    o->bvx = 15.0f * cos_tab(phi) * f->dir; o->bvy = 15.0f * cos_tab(phi - 900);
                } else if (o->cooldown) { /* 2B: hacia arriba */
                    int phi = (int)floorf((60.0f * cos_tab(10 * (int)o->ang)) + 0.5f);
                    o->bvx = 15.0f * cos_tab(phi - 900) * f->dir; o->bvy = 15.0f * cos_tab(phi);
                } else {
                    int phi = (int)floorf((-40.0f * cos_tab(10 * (int)o->ang - 900)) + 0.5f);
                    o->bvx = 15.0f * cos_tab(phi) * f->dir; o->bvy = 15.0f * cos_tab(phi - 900);
                }
            }
        }
        if (air && f->anim.sequence >= 4) ended = 1; /* la 404 acaba al pasar a la seq 4 */
        if (ended && air) { float vy = f->vy; set_action(f, ACT_FALL); f->vy = vy - 0.5f; f->y += -0.5f; f->grav = 0.5f; if (f->practice && !f->regen_t) f->spirit = 1000; return; }
        if (ended) { set_action(f, b2 ? (f->keys[1] > 0 ? ACT_CROUCHED : ACT_STAND_UP) : ACT_STAND); /* 2B sin abajo: se levanta (sanae_normales 637) */ f->vx = 0; if (f->practice && !f->regen_t) f->spirit = 1000; }
        return;
    }
    if (f->ch == 1 && f->action >= 400 && f->action < 700 && !getenv("NT_NOSGEN")) {
        /* Sanae, provisional: B/C, habilidades y hechizos sin modelo propio. Recorre las secuencias del PAT en orden,
           golpea con las cajas de sus poses y al acabar vuelve a de pie / agachada / caída (sin proyectiles todavía) */
        int sq = f->anim.sequence, ps = f->anim.pose, pf = f->anim.pose_frame;
        const T123Pose *p0 = current_pose(f);
        if (f->action >= 510 && f->action <= 513 && sq == 1 && ++f->hold_t >= 10) { t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 2); f->hold_t = 0; return; } /* 510-513: la seq 1 dura 10 pasos (sanae_alt104 2812-2821) */
        if (f->action == 412 && sq == 1 && ++f->hold_t >= 11) { t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 2); f->hold_t = 0; return; } /* 2C: la seq 1 dura 11 pasos (sanae_normales 898-908) */
        int ended = animate(f);
        if (f->action == 412 && sq == 0 && f->anim.sequence == 1) f->hold_t = 0;
        if (f->action >= 510 && f->action <= 513 && sq == 0 && f->anim.sequence == 1) f->hold_t = 0;
        if (f->action >= 510 && f->action <= 513 && sq == 1 && f->anim.sequence != 1) { t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 1); ended = 0; }
        if (f->action == 412 && sq == 1 && f->anim.sequence != 1) { t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 1); ended = 0; } /* la seq 1 da vueltas hasta los 11 pasos */
        if (f->action == 520 && f->anim.sequence == 0 && ps != f->anim.pose && f->anim.pose == 5) {
            /* 520 (421, sanae_603 9813): paga al entrar en la pose 5 y lanza una rana 815 desde (x − 35·dir, 196) con v (4, 17) */
            f->spirit -= 200; add_card_gauge(f, 50);
            for (int i = 0; i < MAX_OBJECTS; i++) if (!f->objs[i].alive) {
                BattleObject *o = &f->objs[i];
                memset(o, 0, sizeof *o);
                o->alive = 1; o->action = 815; o->pseq = 0;
                o->x = f->x - 35.0f * f->dir; o->y = 196.0f; o->bvx = 4.0f * f->dir; o->bvy = 17.0f;
                break;
            }
        }
        if (f->action == 603 && f->anim.sequence == 0 && ps != f->anim.pose && (f->anim.pose == 5 || f->anim.pose == 9 || f->anim.pose == 13 || f->anim.pose == 17))
            for (int i = 0; i < MAX_OBJECTS; i++) if (!f->objs[i].alive) {
                /* hechizo 603 (sanae_hechizos 4140, sanae_603): un 853 cada 8 pasos desde (x + 15·dir, 215), vy 17, gravedad 0,5,
                   vx = 2 + rand(60)/10 (2,1…7,9 en las trazas) */
                BattleObject *o = &f->objs[i];
                memset(o, 0, sizeof *o);
                o->alive = 1; o->action = 853; o->pseq = 0;
                o->x = f->x + 15.0f * f->dir; o->y = 215.0f;
                o->bvx = (2.0f + 0.1f * (float)game_rand(0, 60)) * f->dir; o->bvy = 17.0f;
                break;
            }
        if (f->action == 411 && sq == 0 && f->anim.sequence == 0 && ps != f->anim.pose) {
            /* 6C (sanae_normales 1051-1120): paga al entrar en la pose 1; en la pose 2 nace el torbellino 807 en (x − 20·dir, 120) */
            if (f->anim.pose == 1) { f->spirit -= 200; add_card_gauge(f, 50); if (f->practice) f->prac_wait = 61; } /* en Práctica recupera +6 por paso a los 60 pasos (1114) */
            if (f->anim.pose == 2) for (int i = 0; i < MAX_OBJECTS; i++) if (!f->objs[i].alive) {
                BattleObject *o = &f->objs[i];
                memset(o, 0, sizeof *o);
                o->alive = 1; o->action = 807; o->pseq = 0; o->ppose = 0;
                o->x = f->x - 20.0f * f->dir; o->y = 120.0f;
                break;
            }
        }
        /* B/C y habilidades: sin el botón mantenido, la seq 1 (carga) se salta (sanae_normales 593) */
        if (!ended && sq == 0 && f->anim.sequence == 1 && f->action < 500) {
            int held = f->action < 410 ? f->keys[3] > 0 : f->keys[4] > 0;
            if (!held && f->action >= 410 && f->action != 412 && f->action != 411 && f->action != 415) ended = 1; /* C sin mantener: se acaba con la seq 0 (sanae_basico 1489) */
            else if (!held && f->action != 412 && f->action != 411 && f->action != 415) t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 2);
        }
        /* coste: al entrar en la primera pose sin el bit 0x40 (sanae_basico 1445: 5C; sanae_skills 368: habilidad) */
        const T123Pose *p1 = current_pose(f);
        if (!ended && f->action < 410 && sq == 2 && f->anim.sequence == 3) { f->spirit -= 200; add_card_gauge(f, 30); } /* B: al entrar en la seq 3 (sanae_normales 597) */
        /* habilidades alternativas de Sanae: pagan al entrar en una seq/pose fija (sanae_alt104-110) */
        static const short SKC[][3] = {{500,0,4},{501,0,4},{505,2,0},{506,2,0},{510,1,0},{511,1,0},{512,1,0},{513,1,0},{525,0,4},{530,0,4},
                                       {415,0,1},{543,0,9},{545,0,4},{547,0,4},{550,0,1},{552,0,1},{553,0,1},{565,0,4},{570,0,4}};
        int skc = -1;
        for (unsigned k = 0; k < sizeof SKC / sizeof SKC[0]; k++) if (SKC[k][0] == f->action) skc = (int)k;
        if (skc >= 0 && !getenv("NT_OLDSKC")) {
            if (!ended && f->anim.sequence == SKC[skc][1] && f->anim.pose == SKC[skc][2] && f->anim.pose_frame == 0 && (sq != f->anim.sequence || (SKC[skc][1] == 0 && ps != f->anim.pose))) {
                f->spirit -= 200; add_card_gauge(f, 50); if (f->practice) f->prac_wait = 61;
                if (f->action == 415) f->kanako = 210; /* j6C saca a Kanako: +0x89c = 210 (w104k2 1559) */ /* Práctica: +6 por paso a los 60 pasos (sanae_alt104 1619) */
                int oa = f->action == 565 ? 826 : 0;
                if (oa) for (int i = 0; i < MAX_OBJECTS; i++) if (!f->objs[i].alive) {
                    BattleObject *o = &f->objs[i];
                    memset(o, 0, sizeof *o);
                    o->alive = 1; o->action = oa; o->boost = f->card_boost;
                    if (oa == 826) { o->x = f->x + 100.0f * f->dir; o->y = 0; } /* 565: (x + 100·dir, 0) (sanae_alt104 880) */
                    break;
                }
            }
        } else
        if (!ended && p0 && p1 && (p0->flags & 0x40) && !(p1->flags & 0x40) && f->action >= 410 && f->action < 600 && f->action != 411 && f->action != 520) {
            f->spirit -= 200;
            add_card_gauge(f, f->action < 410 ? 30 : 50);
            if (f->action == 412) for (int k = 0, i = 0; k < 5 && i < MAX_OBJECTS; i++) if (!f->objs[i].alive) {
                /* 2C (sanae_normales 914): cinco 806 desde (x, 400) a 10, en abanico hacia abajo: −50°, −70°, …, −130° */
                BattleObject *o = &f->objs[i];
                memset(o, 0, sizeof *o);
                o->alive = 1; o->action = 806; o->pseq = 4;
                o->x = f->x; o->y = 400.0f;
                int ang = -500 - 200 * k;
                o->bvx = 10.0f * cos_tab(ang) * f->dir; o->bvy = 10.0f * cos_tab(ang - 900);
                k++;
            }
            if (f->action == 410 || f->action == 414) for (int i = 0; i < MAX_OBJECTS; i++) if (!f->objs[i].alive) {
                /* 5C: bola 805 desde (x + 85·dir, 112) a 20, frenando ×0,92 (sanae_basico 1445) */
                BattleObject *o = &f->objs[i];
                memset(o, 0, sizeof *o);
                o->alive = 1; o->action = 805; o->pseq = 0; o->speed = 20.0f;
                o->x = f->x + 85.0f * f->dir; o->y = 112.0f + f->y; o->ux = (float)f->dir; /* j5C: desde y + 112 (sanae_normales 1883) */
                break;
            }
        }
        if (!ended && f->anim.sequence < sq) ended = 1; /* dio la vuelta: se acabó */
        if (!ended && !(f->action == 412 && sq == 1) && !(f->action >= 510 && f->action <= 513 && sq == 1) && f->anim.sequence == sq && (f->anim.pose < ps || (f->anim.pose == ps && f->anim.pose_frame < pf && pf > 0 && ps == 0 && f->anim.pose_frame == 0 && 0) || (f->anim.pose == ps && f->anim.pose_frame <= pf && pf > 0 && f->anim.pose_frame == 0))) {
            /* secuencia en bucle que dio la vuelta: pasa a la siguiente, o se acaba */
            if ((unsigned)sq + 1 < t123_pattern_variant_count(f->pat, f->action)) t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, (uint16_t)(sq + 1));
            else ended = 1;
        }
        /* acciones aéreas: flotan hasta un punto (seq, pose) y desde el segundo paso de esa pose, gravedad 0,5
           (562: seq 2 pose 2, sanae_skills 2406; j5C 414: pose 13 con 0,05 antes, 2224) */
        static const struct { int act, seq, pose; float g0; int endseq; } AIRG[] = {{562, 2, 2, 0.0f, 3}, {542, 2, 2, 0.0f, 3}, {414, 0, 13, 0.05f, 2}, {415, 2, 4, 0.05f, 3}};
        float gg = 0.5f;
        for (unsigned q = 0; q < sizeof AIRG / sizeof AIRG[0]; q++) if (AIRG[q].act == f->action) {
            if (f->y > 0 && f->anim.sequence >= AIRG[q].endseq) ended = 1; /* en el aire, la seq de aterrizaje ya es el final (2413) */
            int before = f->anim.sequence < AIRG[q].seq || (f->anim.sequence == AIRG[q].seq && (f->anim.pose < AIRG[q].pose || (f->anim.pose == AIRG[q].pose && f->anim.pose_frame == 0)));
            gg = (before && !ended) ? AIRG[q].g0 : 0.5f;
        }
        if (f->y > 0 || f->vy != 0) { f->vy -= gg; move(f); f->y += f->vy; /* j5C: 0,05 (sanae_skills 2168) */ if (f->y <= 0) { f->y = 0; f->vy = 0; if (ended) { set_action(f, ACT_LAND); return; } } }
        else move(f);
        if (ended) { set_action(f, f->y > 0 ? ACT_FALL : (f->keys[1] > 0 ? ACT_CROUCH : f->action == 412 ? ACT_STAND_UP : ACT_STAND)); /* 2C: se levanta (sanae_normales 948) */ f->vx = 0; if (f->practice && !f->regen_t) f->spirit = 1000; }
        if (ended && f->action == ACT_STAND && f->keys[0] != 0 && !getenv("NT_OLDEND")) goto sanae_free; /* acaba y echa a andar en el mismo paso (sanae_alt106 1165) */
        return;
    }
    sanae_free:;
    if (f->action == ACT_HIT_LIGHT || f->action == ACT_HIT_MID || f->action == ACT_HIT_BULLET || f->action == ACT_HIT_HOMING || f->action == ACT_HIT_HEAVY) { f->just_recovered = 0; update_hit_reaction(f); if (f->action != ACT_STAND || !((f->keys[2] > 0 && f->keys[2] <= 3) || (!getenv("NT_OLDREC") && f->keys[0] != 0 && f->keys[1] == 0))) return; f->just_recovered = 1; }
    /* aterrizaje: el paso en que y llega a 0 aún es salto; el siguiente pasa a la acción 10 */
    if (((is_jump(f->action) && f->anim.sequence >= 1) || f->action == ACT_J5A || f->action == ACT_J2A || f->action == ACT_J6A ||
         f->action == ACT_J8A || f->action == ACT_J5B || f->action == ACT_J5C) && f->y <= 0 && f->vy < 0) {
        f->vx = f->vy = 0;
        set_action(f, ACT_LAND);
        return;
    }
    int ground_free = f->action == ACT_STAND || f->action == ACT_WALK_F || f->action == ACT_WALK_B;
    int crouching = f->action == ACT_CROUCH || f->action == ACT_CROUCHED;
    /* doble toque: una segunda pulsación en la misma dirección como mucho DASH_WINDOW pasos
       después de la anterior (reimu_dash: 8 pasos entre toques; el máximo falta por medir) */
    int tap_dir = f->keys[0] == 1 ? 1 : f->keys[0] == -1 ? -1 : 0;
    int dash_dir = 0;
    if (tap_dir) {
        if (f->last_tap_dir == tap_dir && f->step - f->last_tap_step <= DASH_WINDOW) dash_dir = tap_dir;
        f->last_tap_dir = tap_dir;
        f->last_tap_step = f->step;
    }
    int dkey = f->keys[5] == 1;
    if (ground_free && dkey && up) {
        /* 8D / 9D / 7D: salto alto (reimu_d 614, 764, 934) */
        set_action(f, (fwd || back) ? ACT_HJUMP_D : ACT_HJUMP);
        f->vx = 0;
        f->fly_ux = fwd ? 8.0f : back ? -8.0f : 0; /* vx al despegar */
        return;
    }
    if (ground_free && dkey && (fwd || back) && !down) dash_dir = fwd ? f->dir : -f->dir; /* 6D / 4D = dash */
    if (((is_jump(f->action) && f->anim.sequence >= 1) || f->action == ACT_FALL || f->action == ACT_HJUMP ||
         f->action == ACT_HJUMP_D) && dkey) {
        /* vuelo (reimu_d 1129-1689): 6 pasos quieta; luego 10 px/paso en la dirección pulsada al
           pulsar D (adelante si no hay ninguna) mientras se mantenga D, 16 pasos como mínimo;
           después frena 9 pasos (vy -0,6) y cae (9) con gravedad 0,6 */
        int h = fwd ? 1 : back ? -1 : 0, v = up ? 1 : down ? -1 : 0;
        if (!h && !v) h = 1;
        float n = (h && v) ? 0.70710678f : 1.0f;
        f->fly_ux = h * n;
        f->fly_uy = v * n;
        set_action(f, ACT_FLY);
        f->vx = f->vy = 0;
        f->dash_t = 0;
        return;
    }
    if (ground_free && dash_dir && !up && !down) {
        set_action(f, dash_dir == f->dir ? ACT_DASH : ACT_BACKDASH);
        f->vx = 0;
        f->dash_t = 0;
        return;
    }
    if (f->action == ACT_DASH && f->keys[2] == 1) {
        /* 66A: A durante el dash; conserva la velocidad del dash menos 0,5 (normales 582) */
        animate(f);
        float v = (f->anim.sequence == 0 && f->anim.pose == 3 && f->anim.pose_frame == 0) ? CP(f)->dash_v0 : f->vx;
        if (f->ch == 1 && v == 0) v = CP(f)->dash_v0; /* Sanae: A en el arranque del dash ya sale a la velocidad del dash (sanae_normales 423) */
        set_action(f, ACT_66A);
        f->vx = v > CP(f)->dash_min && v > 0.5f ? v - 0.5f : v;
        move(f);
        return;
    }
    if (f->action == ACT_FLY) {
        f->dash_t++;
        /* hacia atrás usa las secuencias 3-4 y frena con la 6 (reimu_d 1305-1323) */
        int backf = f->fly_ux < 0, loop_seq = backf ? 4 : 2, brake_seq = backf ? 6 : 5;
        if (f->anim.sequence == loop_seq && !(f->keys[5] > 0) && f->dash_t >= 16) {
            t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, brake_seq);
            f->spirit -= 10; /* -10 por paso de vuelo, incluido el que empieza a frenar */
            f->grav = 0.6f;
            move(f); f->y += f->vy;
            (void)loop_seq;
            return;
        }
        int seq_before = f->anim.sequence;
        int ended = animate(f);
        if (seq_before == brake_seq && (ended || f->anim.sequence != brake_seq)) {
            if (f->practice && !f->regen_t) f->spirit = 1000;
            set_action(f, ACT_FALL);
            move(f); f->y += f->vy;
            return;
        }
        if (seq_before == 0 && f->anim.sequence == 1) {
            f->vx = 10.0f * f->fly_ux;
            f->vy = 10.0f * f->fly_uy;
            if (backf) t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 3);
        }
        if (f->anim.sequence == brake_seq) { f->vy -= 0.6f; f->spirit += 6; } /* al frenar recupera 6 por paso */
        else if (f->anim.sequence >= 1) f->spirit -= 10;
        if (f->anim.sequence >= 1) { move(f); f->y += f->vy; if (f->y < 0) f->y = 0; }
        return;
    }
    if (f->action == ACT_DASH || f->action == ACT_DASH_STOP) {
        /* 200: 6 pasos quieto; en la pose 3, vx 15,5 y luego -0,5 por paso hasta 8 mientras
           se mantenga adelante; tras 9 pasos en marcha, al soltar pasa a 204, que frena 0,75 */
        int ended = animate(f);
        if (f->action == ACT_DASH) {
            if (f->anim.sequence == 0 && f->anim.pose == 3 && f->anim.pose_frame == 0) f->vx = CP(f)->dash_v0, f->dash_t = 0;
            else if (f->vx > 0) {
                f->dash_t++;
                float mn = CP(f)->dash_min;
                f->vx = f->vx - 0.5f < mn ? (f->vx > mn ? mn : f->vx) : f->vx - 0.5f;
                if (!fwd && f->dash_t >= (f->ch == 1 ? 8 : 9)) { float v = f->vx; set_action(f, ACT_DASH_STOP); f->vx = v; } /* Sanae: 8 pasos como mínimo (sanae_dash 384) */
            }
        } else {
            if (ended && f->ch == 1 && !getenv("NT_OLDSTOP")) { float v = f->vx - CP(f)->dash_stop; set_action(f, ACT_STAND); f->vx = v > 0 ? v : 0; f->x += f->vx * f->dir; f->x = f->x < 40 ? 40 : f->x > 1240 ? 1240 : f->x; return; } /* Sanae: el paso en que acaba aún avanza media vx (sanae_dash 298) */
            if (ended) { set_action(f, ACT_STAND); f->vx = 0; return; }
            if (f->anim.pose_frame > 0 || f->anim.pose > 0) f->vx = f->vx - CP(f)->dash_stop > 0 ? f->vx - CP(f)->dash_stop : 0;
        }
        move(f);
        return;
    }
    if (f->action == ACT_BACKDASH) {
        /* 201: secuencia 0 quieto (6 pasos); al pasar a la 1, salto bajo vx -14, vy 4, gravedad
           0,5; al tocar el suelo, secuencia 3 frenando +3 por paso; al acabar, de pie */
        int seq_before = f->anim.sequence;
        if (f->anim.sequence >= 1 && f->anim.sequence <= 2 && f->y <= 0 && f->vy < 0) {
            t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 3);
            f->vy = 0;
            f->y = 0;
            move(f);
            return;
        }
        int ended = animate(f);
        if (ended || (seq_before == 3 && f->anim.sequence != 3)) { set_action(f, ACT_STAND); f->vx = 0; return; }
        if (seq_before == 0 && f->anim.sequence == 1) { f->vx = f->ch == 1 ? -10.0f : -14.0f; f->vy = 4.0f; move(f); f->y += f->vy; return; } /* Sanae: −10 (sanae_dash 476) */
        if (f->anim.sequence == 3) { float br = f->ch == 1 ? 2.0f : 3.0f; f->vx = f->vx + br > 0 ? 0 : f->vx + br; move(f); return; } /* Sanae frena 2 (sanae_dash 499) */
        if (f->anim.sequence >= 1) air_physics_g(f, f->ch == 1 ? 0.4f : 0.5f);
        return;
    }
    int jrec = f->just_recovered; f->just_recovered = 0;
    if ((ground_free || crouching) && (f->keys[2] == 1 || (jrec && f->keys[2] > 0 && f->keys[2] <= 3))) { /* búfer al salir del aturdimiento (deck_vs 832: A pulsada hace 3 pasos) */
        int a;
        if (down && fwd) a = ACT_3A;
        else if (down) a = ACT_2A;
        else if (fwd) a = ACT_6A;
        else {
            /* 5A cercano (300) o lejano (301): en las trazas, 300 hasta 112,5 px y 301 desde
               139,5 px; el umbral exacto falta por medir */
            float d = f->opponent_x - f->x;
            if (d < 0) d = -d;
            a = d <= A_NEAR_DIST ? ACT_5A : ACT_F5A;
        }
        set_action(f, a);
        f->vx = 0;
        return;
    }
    /* la pulsación de carta queda guardada unos pasos y se usa en cuanto el movimiento actual lo
       permite: libre, levantándose, 5A... o 2B/6B/2C ya pasada su preparación (reimu_hechizos2
       4391 → 4396; con la carta 1 en 3401 salió al instante) */
    if (f->keys[7] == 1) f->card_buf = 15; /* ventana como la de los comandos (15): 8 pasos de espera confirmados en hechizos5 6169 → 6177 */ else if (f->card_buf > 0) f->card_buf--;
    int card_now = f->card_buf > 0;
    int in_heavy = f->action == ACT_2B || f->action == ACT_6B || f->action == ACT_2C;
    /* la ventana de cancelación es el bit 0x20 de los flags de la pose (SokuLib: FrameFlags::cancellable);
       coincide con lo medido: 2B desde la secuencia 2, 5A desde su recuperación */
    const T123Pose *cp = current_pose(f);
    int card_ok = ground_free || f->action == ACT_STAND_UP ||
                  ((in_heavy || (is_ground_attack(f->action) && (f->ch != 1 || getenv("NT_OLDCANCEL") || f->card_buf == 15))) && cp && (cp->flags & 0x20)); /* Sanae: desde un ataque la carta no queda guardada (sanae_h202 3657) */
    if (f->keys[6] == 1 && f->hand_count > 1) {
        /* cambio de carta: la primera pasa al final (sin medir el orden exacto) */
        int c0 = f->hand[0];
        for (int i = 0; i + 1 < f->hand_count; i++) f->hand[i] = f->hand[i + 1];
        f->hand[f->hand_count - 1] = c0;
    }
    if (card_ok && card_now && try_use_card(f)) return;
    if ((ground_free || crouching) && (f->keys[3] == 1 || f->keys[4] == 1)) {
        /* habilidades: patrones del búfer en el orden de 0x487020; B → +0, C → +1 sobre la
           acción base (236: 500, 214: 520, 421: 540, 623: 560). Movimiento sin modelar. */
        static const struct { const char *pat; int base, sanae; } skills[] = {
            {"623X", 560, 540}, {"421X", 540, 520}, {"214X", 520, 560}, {"236X", 500, 500}}; /* Sanae: 623 → 540, 214 → 560 (sanae_skills); 421 → 520 sin medir */
        for (int k = 0; k < 4; k++) {
            uint8_t m = t123_input_match(&f->hist, skills[k].pat, getenv("NT_WIN") ? atoi(getenv("NT_WIN")) : 15, (int8_t)f->dir);
            int sv = f->ch == 1 ? f->skill_variant[(skills[k].sanae - 500) / 20] : 0;
            if (f->ch == 1 && skills[k].sanae == 540 && f->kanako > 0 && !getenv("NT_NOKAN")) continue; /* con Kanako en juego (+0x89c > 0) no sale la 623 (sanae_alt106 1267; 0x74cae0 línea 544) */
            if (f->ch == 1 && sv && (m == 2 || m == 3) && t123_pattern_variant_count(f->pat, skills[k].sanae + 5 * sv + (m - 2)) > 0) {
                /* Sanae con carta alternativa: la ranura pasa a base + 5·variante (sanae_alt104 2878) */
                set_action(f, skills[k].sanae + 5 * sv + (m - 2));
                f->vx = 0; f->dash_t = 0; t123_input_history_reset(&f->hist, 0);
                return;
            }
            if (f->ch == 1 && ((m == 3 && skills[k].sanae != 500) || skills[k].sanae == 520)) continue; /* 421 tampoco: sale 5B (sanae_skills 1553) */ /* Sanae: 214C sale como 5C (sanae_skills 953); la C de 623/421 sin medir */
            if (m == 2 || m == 3) {
                set_action(f, (f->ch == 1 ? skills[k].sanae : skills[k].base) + (m - 2));
                f->vx = 0;
                f->dash_t = 0;
                t123_input_history_reset(&f->hist, 0);
                return;
            }
        }
        int b = f->keys[3] == 1;
        /* Reimu no tiene 6C: adelante+C sale 5C (reimu_normales, paso 1210) */
        set_action(f, down ? (b ? ACT_2B : ACT_2C) : (b && fwd) ? ACT_6B : b ? ACT_5B : (fwd && f->ch == 1) ? 411 : ACT_5C); /* 6C de Sanae: 411 (sanae_normales 1051) */
        f->vx = 0;
        return;
    }
    if (f->action == ACT_2B || f->action == ACT_6B || f->action == ACT_2C) {
        /* sin desplazamiento; 2B termina levantándose (3), 6B y 2C de pie. Sus balas aún no
           están modeladas */
        int seq_before = f->anim.sequence;
        if (f->action == ACT_2C && f->anim.sequence == 1 && ++f->dash_t >= 21) {
            /* 2C mantiene la secuencia 1 (en bucle) 21 pasos (normales 1066-1087) */
            t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 2);
            return;
        }
        if (f->action == ACT_2B && f->anim.sequence == 2 && ++f->dash_t >= 12) {
            /* 2B mantiene la secuencia 2 (en bucle) 12 pasos y pasa a la 3 (normales 765) */
            t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 3);
            return;
        }
        int ended = animate(f);
        if ((f->action == ACT_2B || f->action == ACT_6B) && seq_before == 3 && f->anim.sequence != 3) ended = 1; /* acaban con la 3 */
        if (ended) {
            set_action(f, f->action == ACT_2B ? ACT_STAND_UP : ACT_STAND);
            if (f->practice && !f->regen_t) f->spirit = 1000;
            return;
        }
        if (f->action == ACT_2C && f->anim.sequence == 0 && f->anim.pose == 5 && f->anim.pose_frame == 0) {
            /* 2C (normales 1064): -200 de espíritu y un pilar de 10 segmentos */
            f->spirit -= 200;
            f->pillar_left = 10;
            add_card_gauge(f, 50);
            f->pillar_timer = 0;
            f->pillar_x = f->x;
            f->dash_t = 0;
        }
        if (f->action == ACT_6B && f->anim.sequence == 2 && f->anim.pose_frame == 0 && f->anim.pose < 5) {
            /* 6B (normales 903-915): como 5B pero hacia arriba, a 45, 40, 35, 30 y 25 grados
               desde (x + 90, 158); -200 de espíritu con la primera */
            if (f->anim.pose == 0) f->spirit -= 200;
            spawn_object(f, OBJ_AMULET, 45.0f - 5.0f * f->anim.pose, 90.0f, 158.0f, 15.0f);
        }
        if (f->action == ACT_2B && seq_before == 1 && f->anim.sequence == 2) {
            /* 2B (normales 753): -200 de espíritu y una onda por el suelo (807) en x + 114 a
               20 px/paso; no avanza en el paso en que nace */
            f->spirit -= 200;
            spawn_object(f, OBJ_WAVE, 0.0f, 114.0f, 0.0f, 20.0f);
            f->dash_t = 0;
            if (f->card_buf > 0) try_use_card(f); /* la carta guardada cancela justo después de soltar la onda (hechizos2 4396) */
        }
        return;
    }
    if (f->action == ACT_66A) {
        /* vx del dash hasta la pose 3 (vx 10); desde el 2.º paso de la pose 5, -1 por paso */
        if (animate(f)) { set_action(f, ACT_STAND); f->vx = 0; return; }
        if (f->anim.pose == 3 && f->anim.pose_frame == 0) f->vx = 10;
        else if (f->anim.pose > 5 || (f->anim.pose == 5 && f->anim.pose_frame > 0)) f->vx = f->vx - 1 < 0 ? 0 : f->vx - 1;
        move(f);
        return;
    }
    if (f->action == 690) {
        if (animate(f)) set_action(f, f->keys[1] > 0 ? ACT_CROUCH : f->practice ? ACT_STAND_UP : ACT_STAND);
        return;
    }
    if (f->action == 694) {
        /* la secuencia 1 (en bucle) dura 21 pasos (reimu_hechizos 3524-3544) */
        if (f->anim.sequence == 1 && ++f->hold_t >= 21) {
            t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 2);
            f->hold_t = 0;
            return;
        }
        if (animate(f)) set_action(f, f->keys[1] > 0 ? ACT_CROUCH : ACT_STAND); /* con abajo pulsado pasa directo a agacharse (3565) */
        return;
    }
    if (f->action == 614) {
        /* hechizo 214 (coste 3, reimu_hechizos5 3199-3444): tras el parón da tres saltos hacia el rival (seq 1 y 2: vx 6, vy
           10 y gravedad 1,25; seq 3 al aterrizar, 2 pasos; entre saltos vuelve a la pose 3 de la seq 0); después seq 4 y la
           patada de dos golpes (seq 5 y 6; seq 7 al aterrizar): hechizos5 3199-3444 y 6177-6380 */
        int seq_before = f->anim.sequence, pose_before = f->anim.pose;
        if (f->anim.sequence == 3 && f->hold_t2 == 1 + 1) {
            /* los 2 pasos de la secuencia 3 ya pasaron: salta otra vez o va a la patada */
            f->hold_t2 = 0;
            if (f->dash_t < 3) { t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 0); f->anim.pose = 3; }
            else t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 4);
            return;
        }
        if (f->anim.sequence == 3) f->hold_t2++; else f->hold_t2 = 0;
        if ((f->anim.sequence == 5 || f->anim.sequence == 6) && f->y <= 0 && f->vy < 0) {
            /* la patada acaba al llegar al suelo: seq 7 quieta (hechizos5 3424) */
            f->vx = f->vy = 0;
            t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 7);
            return;
        }
        if ((f->anim.sequence == 1 || f->anim.sequence == 2) && f->y <= 0 && f->vy < 0) {
            /* el paso en que y llega a 0 sigue en el aire; el siguiente pasa a la seq 3, quieta */
            f->vx = f->vy = 0;
            t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 3);
            f->hold_t2 = 1;
            return;
        }
        if (animate(f)) { set_action(f, f->keys[1] > 0 ? ACT_CROUCH : ACT_STAND); if (f->practice && !f->regen_t) f->spirit = 1000; return; }
        if (seq_before == 0 && f->anim.sequence == 1) { f->dash_t++; f->vx = 6.0f; f->vy = 10.0f; f->dir = f->opponent_x >= f->x ? 1 : -1; move(f); f->y += f->vy; return; }
        if (seq_before == 4 && f->anim.sequence == 5) { f->vx = 6.0f; f->vy = 18.5f; move(f); f->y += f->vy; return; } /* patada: sale ya saltando (si golpea, el parón de 10 pasos la congela; hechizos5 6294) */
        if (f->anim.sequence == 5 && pose_before == 5 && f->anim.pose == 6) { f->vx = 3.0f; f->vy = 6.25f; move(f); f->y += f->vy; return; } /* sin golpe también avanza ese paso (hechizos5 6306) */
        if (f->anim.sequence == 5 || f->anim.sequence == 6) {
            /* gravedad 0,1 si la pose de antes del paso era la 6 o la 7 de la seq 5, y 0,5 el resto (hechizos5 3337-3424) */
            f->vy -= (seq_before == 5 && pose_before >= 6 && pose_before <= 7) ? 0.1f : 0.5f;
            move(f); f->y += f->vy;
            if (f->y < 0) f->y = 0;
            return;
        }
        if (f->anim.sequence == 1 || f->anim.sequence == 2) {
            f->vy -= 1.25f;
            move(f); f->y += f->vy;
            if (f->y < 0) f->y = 0;
        }
        return;
    }
    if (f->action == 607) {
        /* rayos del 607 (b607mid, n607 3154-3224): desde el paso siguiente al inicio de la secuencia 1, un anillo cada 5 pasos
           (15 en total) de 4 rayos 857 alrededor de (x + 18, 120); el anillo k sale a 8,5 + 12,75·k con ángulo 90·m − 25·k */
        if (f->anim.sequence == 1 && !getenv("NT_NO607")) {
            int t = f->hold_t2++;
            if (t >= 101) { t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 2); return; } /* la secuencia 1 se repite 102 pasos (n607 3153-3254) */
            int t0 = getenv("NT_607T0") ? atoi(getenv("NT_607T0")) : 1;
            if (t >= t0 && (t - t0) % 5 == 0 && (t - t0) / 5 < 15) {
                int k = (t - t0) / 5;
                for (int m = 0; m < 4; m++) for (int i = 0; i < MAX_OBJECTS; i++) if (!f->objs[i].alive) {
                    BattleObject *o = &f->objs[i];
                    memset(o, 0, sizeof *o);
                    int pa = 90 * m - 25 * k; /* ángulo del padre, en grados (y hacia arriba) */
                    float sp = 8.5f + 12.75f * (float)k;
                    o->alive = 1; o->action = 857; o->pseq = 3;
                    o->bx = f->x + 18.0f * f->dir; o->by = 120.0f;
                    o->bvx = sp * cos_tab(10 * pa) * f->dir; o->bvy = sp * cos_tab(10 * pa - 900);
                    o->x = o->bx + o->bvx; o->y = o->by + o->bvy; /* el paso en que nace ya se ha movido una vez */
                    int ra = -pa - 135; while (ra <= -180) ra += 360; while (ra > 180) ra -= 360;
                    o->ang = (float)ra;
                    o->boost = f->card_boost;
                    break;
                }
            }
        } else if (f->anim.sequence == 0) f->hold_t2 = 0;
        if (animate(f)) { set_action(f, f->keys[1] > 0 ? ACT_CROUCH : ACT_STAND); if (f->practice && !f->regen_t) f->spirit = 1000; }
        return;
    }
    if (f->action == 610) {
        /* hechizo 210 (coste 4, reimu_hechizos5 8479-8601): Reimu quieta, sin daño. En la pose 7 de la secuencia 0
           queda un campo (859) unos 122 pasos. La secuencia 1 dura 62 pasos; el espíritu sube 6 por
           paso desde el paso 80 */
        int pose_before = f->anim.pose, seq_before = f->anim.sequence;
        if (f->anim.sequence == 1 && ++f->hold_t >= 62) {
            t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 2);
            f->hold_t = 0;
            return;
        }
        if (animate(f)) { set_action(f, f->keys[1] > 0 ? ACT_CROUCH : ACT_STAND); if (f->practice && !f->regen_t) f->spirit = 1000; return; }
        if (seq_before == 0 && pose_before == 6 && f->anim.pose == 7) spawn_object(f, OBJ_FIELD, 0.0f, 0.0f, f->y, 0.0f);
        return;
    }
    if (f->action == 619) {
        /* hechizo 219 (coste 5, reimu_hechizos5 4849-4931): Reimu quieta. En la pose 5 de la secuencia 0 salen 7
           sellos (869) que giran en elipse alrededor de (x, y + 100) unos 916 pasos (órbita aproximada; sin daño en
           la traza: el rival estaba lejos). La secuencia 1 dura 21 pasos */
        int pose_before = f->anim.pose, seq_before = f->anim.sequence;
        if (f->anim.sequence == 1 && ++f->hold_t >= 21) { t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 2); f->hold_t = 0; return; }
        if (animate(f)) { set_action(f, f->keys[1] > 0 ? ACT_CROUCH : ACT_STAND); if (f->practice && !f->regen_t) f->spirit = 1000; return; }
        if (seq_before == 0 && pose_before == 4 && f->anim.pose == 5) {
            for (int k = 0; k < 7; k++) {
                spawn_object(f, OBJ_SEAL2, 0.0f, 0.0f, f->y + 100.0f, 0.0f);
                for (int i = MAX_OBJECTS - 1; i >= 0; i--) {
                    BattleObject *o = &f->objs[i];
                    if (o->alive && o->action == OBJ_SEAL2 && o->age == 0 && !o->since_hit) { o->since_hit = 1; o->ang = 360.0f * (float)k / 7.0f; o->ux = f->x; break; }
                }
            }
        }
        return;
    }
    if (f->action == 604) {
        /* hechizo 204 (coste 2, reimu_hechizos4 6097-6257): Reimu quieta. Al entrar en la pose 8 de la
           secuencia 0 queda una columna (854) en su sitio durante 320 pasos. La secuencia 2 (en bucle)
           dura 61 pasos. Los golpes (400 de daño, caja 250x290) no están comprobados */
        int pose_before = f->anim.pose, seq_before = f->anim.sequence;
        if (f->anim.sequence == 2 && ++f->hold_t >= 61) { t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 3); f->hold_t = 0; return; }
        if (animate(f)) { set_action(f, f->keys[1] > 0 ? ACT_CROUCH : ACT_STAND); if (f->practice && !f->regen_t) f->spirit = 1000; return; }
        if (seq_before == 0 && pose_before == 7 && f->anim.pose == 8) spawn_object(f, OBJ_BARRIER, 0.0f, 0.0f, f->y, 0.0f);
        return;
    }
    if (f->action == 606) {
        /* hechizo 206 (coste 4, reimu_hechizos4 4122-4366): Reimu quieta. En el segundo paso de la pose 7
           de la secuencia 0 aparece una columna (856) sobre Reimu. Secuencia 1 de 92 pasos, 2 de 72; el
           espíritu sube 6 por paso desde el paso 28 de la secuencia 1. Sus golpes (130 de daño, ±175) no
           están comprobados: en la traza el rival estaba lejos */
        int pose_before = f->anim.pose, seq_before = f->anim.sequence;
        if (f->anim.sequence == 1 && ++f->hold_t >= 92) { t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 2); f->hold_t = 0; return; }
        if (f->anim.sequence == 2 && ++f->hold_t >= 72) { t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 3); f->hold_t = 0; return; }
        if (animate(f)) { set_action(f, f->keys[1] > 0 ? ACT_CROUCH : ACT_STAND); if (f->practice && !f->regen_t) f->spirit = 1000; return; }
        (void)pose_before; (void)seq_before;
        if (f->anim.sequence == 0 && f->anim.pose == 7 && f->anim.pose_frame == 1) spawn_object(f, OBJ_PILLAR2, 0.0f, 0.0f, f->y, 0.0f);
        return;
    }
    if (f->action == 609) {
        /* hechizo 209 (coste 2, reimu_hechizos4 2797-2925): Reimu quieta. Al entrar en la pose 5 de la
           secuencia 0 sale una esfera grande en (x + 228, y + 93) que no se mueve (objeto 852) */
        int pose_before = f->anim.pose, seq_before = f->anim.sequence;
        if (f->anim.sequence == 1 && ++f->hold_t >= 42) { /* la secuencia 1 (en bucle) dura 42 pasos */
            t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 2);
            f->hold_t = 0;
            return;
        }
        if (f->anim.sequence == 2 && ++f->hold_t >= 26) { /* y la 2 dura 26 */
            t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 3);
            f->hold_t = 0;
            return;
        }
        if (animate(f)) { set_action(f, f->keys[1] > 0 ? ACT_CROUCH : ACT_STAND); if (f->practice && !f->regen_t) f->spirit = 1000; return; }
        if (seq_before == 0 && pose_before == 4 && f->anim.pose == 5) {
            spawn_object(f, OBJ_YY, 0.0f, 228.0f, f->y + 93.0f, 0.0f);
        }
        return;
    }
    if (f->action == 601) {
        /* hechizo 201 (coste 5, reimu_hechizos2 7361-7506): la secuencia 1 (en bucle) dura 62 pasos; en
           ella salen 10 orbes 853 cada 5 pasos (tipos 0, 1, 2 en ciclo, a -2,6, 34 y 70 grados) desde
           (x + 18, y + 120) con velocidad 15; desde el paso 12 de la secuencia el espíritu sube
           6 por paso. Sin movimiento propio */
        if (f->anim.sequence == 1 && ++f->hold_t >= 62) {
            t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 2);
            f->hold_t = 0;
            return;
        }
        if (animate(f)) { set_action(f, f->keys[1] > 0 ? ACT_CROUCH : ACT_STAND); if (f->practice && !f->regen_t) f->spirit = 1000; }
        if (f->anim.sequence == 1 && f->action == 601) {
            if (f->hold_t % 5 == 1 && f->hold_t <= 46) {
                /* diez orbes en anillo: el primero sale a -2,6 grados (hacia el rival) y los demás a
                   34, 70, 106, 142, -178, -142, -106, -70 y -34; tipo = n mod 3 */
                int n = f->hold_t / 5, k = n % 3;
                spawn_object(f, OBJ_ORB2, n == 0 ? -2.6f : (n <= 4 ? -2.0f : 2.0f) + 36.0f * (float)n, 18.0f, f->y + 120.0f, 15.0f); /* la segunda mitad del anillo es el espejo: -178, -142, -106, -70, -34 */
                for (int i = MAX_OBJECTS - 1; i >= 0; i--) {
                    BattleObject *o = &f->objs[i];
                    if (o->alive && o->action == OBJ_ORB2 && o->age == 0 && !o->since_hit) {
                        o->x = f->x + 18.0f * f->dir; /* el origen es el ancla, sin desplazamiento propio */
                        o->cooldown = k; /* tipo, para dibujar */
                        o->since_hit = 1; /* marca de ya preparado */
                        /* o->ang conserva el rumbo en grados que dejó spawn_object */
                        break;
                    }
                }
            }
        }
        return;
    }
    if (f->action == 600) {
        /* el espíritu sube 6 por paso desde el paso 28 de la secuencia 1 (reimu_hechizos3 3452) y sigue
           hasta 1000 aunque acabe la secuencia */

        /* hechizo 200 (reimu_usocarta 1919-): en el suelo, sin moverse; la secuencia 1 (en
           bucle) dura 32 pasos (1971-2002) */
        if (f->anim.sequence == 1 && ++f->hold_t >= 32) {
            t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 2);
            f->hold_t = 0;
            return;
        }
        if (animate(f)) { set_action(f, f->keys[1] > 0 ? ACT_CROUCH : ACT_STAND); if (f->practice && !f->regen_t) f->spirit = 1000; }
        /* 5 pares de proyectiles 850 (reimu_usocarta 1972-1992): cada 5 pasos desde que
           empieza la secuencia 1, en un anillo de radio 35 alrededor de (x + 18, y + 120), con
           el par simétrico respecto a esa altura. (secuencia, ángulo, el de abajo primero) */
        if (f->anim.sequence == 1 && f->hold_t % 5 == 1 && f->hold_t <= 21) {
            static const struct { int seq; float deg; int low_first; } pat[5] = {
                {3, 225, 1}, {4, 195, 1}, {5, 195, 0}, {3, 225, 0}, {4, 255, 0}};
            int k = f->hold_t / 5;
            for (int j = 0; j < 2; j++) {
                int low = (j == 0) == pat[k].low_first;
                float a = (low ? pat[k].deg : 360.0f - pat[k].deg) * 3.14159265358979f / 180.0f;
                float cx = f->x + 18.0f * f->dir, cy = f->y + 120.0f;
                spawn_object(f, OBJ_STAR, 0, 0, 0, 15.0f);
                for (int i = MAX_OBJECTS - 1; i >= 0; i--) {
                    BattleObject *o = &f->objs[i];
                    if (!o->alive || o->action != OBJ_STAR || o->age != 0 || o->cooldown) continue;
                    o->ux = cosf(a) * f->dir; o->uy = sinf(a);
                    o->x = cx + 35.0f * o->ux; o->y = cy + 35.0f * o->uy;
                    o->cooldown = pat[k].seq; /* guarda la secuencia (3, 4 o 5) */
                    break;
                }
            }
        }
        return;
    }
    if (f->action == 608) {
        /* hechizo 208 (reimu_usocarta 1779-1898): al entrar en la pose 5 de la secuencia 0
           salta con vx -2 y vy 7,5 (ese paso ya se mueve); después la gravedad es 0,3. La
           secuencia 1 (en bucle) dura 22 pasos y el paso del cambio a la 2 no aplica gravedad.
           Al tocar el suelo se queda en y = 0 y el paso siguiente aterriza (secuencia 3, quieto) */
        if (f->anim.sequence == 1 && ++f->hold_t >= 22) {
            t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 2);
            f->hold_t = 0;
            move(f);
            f->y += f->vy;
            if (f->y <= 0) f->y = 0;
            return;
        }
        if (f->anim.sequence == 2 && f->y <= 0) {
            t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 3);
            f->vx = f->vy = 0;
            return;
        }
        int seq_before = f->anim.sequence, pose_before = f->anim.pose;
        int ended = animate(f);
        if (ended || (seq_before == 3 && f->anim.sequence != 3)) { if (f->practice && !f->regen_t) f->spirit = 1000; set_action(f, f->keys[1] > 0 ? ACT_CROUCH : ACT_STAND); /* con abajo pulsado pasa directo a agacharse (hechizos3 3161) */ return; }
        if (seq_before == 0 && pose_before == 4 && f->anim.pose == 5) {
            f->vx = -2.0f;
            f->vy = 7.5f;
        } else if ((f->anim.sequence == 0 && f->anim.pose >= 5) || f->anim.sequence == 1 || f->anim.sequence == 2) {
            f->vy -= 0.3f;
        } else return;
        move(f);
        /* esferas 858: al entrar en la pose 10 y cada 6 pasos, 3 en total, desde (x + 80,
           y + 120) con x ya movida e y aún sin mover; velocidad 15 a 10, 20 y 30 grados de
           la vertical hacia delante (reimu_usocarta 1845, 1851, 1857) */
        if (seq_before == 0 && pose_before == 9 && f->anim.pose == 10) f->dash_t = 0;
        if (f->anim.sequence == 1 || (f->anim.sequence == 0 && f->anim.pose == 10)) {
            if (f->dash_t % 6 == 0 && f->dash_t <= 12) {
                int k = f->dash_t / 6 + 1;
                float yb = f->y;
                spawn_object(f, OBJ_ORB, 90.0f - 10.0f * k, 80.0f, 0.0f, 15.0f);
                for (int i = MAX_OBJECTS - 1; i >= 0; i--)
                    if (f->objs[i].alive && f->objs[i].action == OBJ_ORB && f->objs[i].age == 0 && f->objs[i].speed > 0) {
                        BattleObject *o = &f->objs[i];
                        o->y = yb + 120.0f;
                        o->ux *= 15.0f; o->uy *= 15.0f; /* aquí ux/uy son la velocidad */
                        o->speed = 0;
                        o->ang = 0; /* aquí ang cuenta los pasos de la parada en el vértice */
                        break;
                    }
            }
            f->dash_t++;
        }
        f->y += f->vy;
        if (f->y <= 0) f->y = 0;
        return;
    }
    if (f->action == 500 || f->action == 501) {
        /* 236B/C en el suelo (reimu_236 564-630): como j236 pero sin flotar. B salta de la
           secuencia 0 a la 2; C pasa 8 pasos por la 1; la 3 dura 11 pasos. -200 de espíritu y
           dos amuletos (810) a ±20 grados a los 19 (B) o 27 (C) pasos */
        ++f->dash_t;
        if (f->dash_t == (f->action == 500 ? 19 : 27)) {
            f->spirit -= 200;
            spawn_object(f, OBJ_AMULET2, 20.0f, 114.0f, 96.0f, 15.0f);
            spawn_object(f, OBJ_AMULET2, -20.0f, 114.0f, 96.0f, 15.0f);
        }
        if (f->action == 501 && f->anim.sequence == 1 && ++f->hold_t >= 8) {
            t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 2);
            return;
        }
        if (f->anim.sequence == 3 && ++f->hold_t2 >= 11) {
            t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 4);
            return;
        }
        if (f->anim.sequence != 1) f->hold_t = 0;
        if (f->anim.sequence != 3) f->hold_t2 = 0;
        int seq_before = f->anim.sequence;
        int ended = animate(f);
        if (f->action == 500 && seq_before == 0 && f->anim.sequence == 1)
            t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 2);
        if (ended || (seq_before == 4 && f->anim.sequence != 4)) {
            set_action(f, ACT_STAND);
            if (f->practice && !f->regen_t) f->spirit = 1000;
        }
        return;
    }
    if (f->action == 540 || f->action == 541) {
        /* 421 (skills 1050-1136, 2264): 27 pasos quieta (sin gravedad aunque esté en el aire);
           en la secuencia 2, -200 de espíritu y reaparece en x = rival - 180 (según su
           orientación), y = 200, con vx 6, vy 8 y gravedad 0,7; en la pose 7 cae en picado a
           (7,5, -24) sin gravedad; al tocar el suelo, secuencia 4 (20 pasos) y de pie */
        if (f->anim.sequence == 3 && f->y <= 0 && f->vy < 0) {
            f->y = 0; f->vx = f->vy = 0;
            t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 4);
            return;
        }
        int seq_before = f->anim.sequence, pose_before = f->anim.pose;
        /* lanzado con carta, la pose 5 de la secuencia 2 dura 4 pasos en vez de 7
           (reimu_hechizos2 3108-3111 contra reimu_skills 1087-1093); sin explicar */
        if (f->card_boost && seq_before == 2 && pose_before == 5 && f->anim.pose_frame == 3) f->anim.pose_frame = (uint16_t)(f->anim.duration - 1);
        int ended = animate(f);
        if (ended || (seq_before == 4 && f->anim.sequence != 4)) {
            set_action(f, ACT_STAND);
            if (f->practice && !f->regen_t) f->spirit = 1000;
            return;
        }
        if (seq_before == 1 && f->anim.sequence == 2) {
            f->spirit -= 200;
            f->dir = f->opponent_x >= f->x ? 1 : -1;
            f->x = f->opponent_x - 180.0f * f->dir;
            f->y = 200.0f;
            f->vx = 6.0f; f->vy = 8.0f; f->grav = 0.7f;
            move(f); f->y += f->vy;
            return;
        }
        if (f->anim.sequence == 2 && f->anim.pose == 7 && pose_before == 6) { f->vx = 7.5f; f->vy = -24.0f; add_card_gauge(f, 50); /* +50 al empezar el picado (hechizos2 3114) */ }
        if (f->anim.sequence == 2 && f->anim.pose < 7) { air_physics(f); return; }
        if (f->anim.sequence >= 2 && f->anim.sequence <= 3) { move(f); f->y += f->vy; if (f->y < 0) f->y = 0; }
        return;
    }
    if ((f->action >= 502 && f->action <= 503) || (f->action >= 522 && f->action <= 523)) {
        /* habilidades en el aire (skills 1464-2064): flotan con vy constante hasta la
           secuencia 4, donde cae con gravedad 0,6 desde su 2.º paso; al acabar, caída (9).
           j214 suelta la esfera 815 a los 23 pasos desde (x - 55, y + 107); j236, los
           amuletos 810 (aún sin modelar) */
        int j214 = f->action >= 522;
        ++f->dash_t;
        if (j214 && f->anim.sequence == 1 && !(f->keys[f->action == 522 ? 3 : 4] > 0)) {
            t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 2);
            move(f); f->y += f->vy;
            return;
        }
        if (j214 && f->dash_t == 23) {
            f->spirit -= 200;
            float sx = f->x;
            f->x = f->x - 181.0f * f->dir; /* origen = x - 55 en la dirección de la esfera */
            spawn_object(f, OBJ_SEAL, 0.0f, 126.0f, f->y + 107.0f, f->action == 522 ? 12.0f : 25.0f);
            f->x = sx;
        }
        if (!j214 && f->dash_t == (f->action == 502 ? 16 : 24)) {
            /* amuletos 810 (reimu_236 1194): a (x + 50, y + 108) con la y de antes de moverse,
               a ±20 grados y velocidad 15; el de abajo primero */
            f->spirit -= 200;
            spawn_object(f, OBJ_AMULET2, -20.0f, 50.0f, f->y + 108.0f, 15.0f);
            spawn_object(f, OBJ_AMULET2, 20.0f, 50.0f, f->y + 108.0f, 15.0f);
        }
        if (!j214 && f->anim.sequence == 3 && ++f->hold_t2 >= 11) {
            /* la secuencia 3 (en bucle) dura 11 pasos (skills 1881-1892) */
            t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 4);
            move(f); f->y += f->vy;
            return;
        }
        if (f->action == 503 && f->anim.sequence == 1 && ++f->hold_t >= 8) {
            /* j236C: la secuencia 1 (en bucle) dura 8 pasos (skills 2076-2084) */
            t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 2);
            move(f); f->y += f->vy;
            return;
        }
        if (f->anim.sequence != 1) f->hold_t = 0;
        if (f->anim.sequence != 3) f->hold_t2 = 0;
        int seq_before = f->anim.sequence;
        int ended = animate(f);
        /* j236B salta de la secuencia 0 a la 2; la 1 es solo de la versión C */
        if (f->action == 502 && seq_before == 0 && f->anim.sequence == 1)
            t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 2);
        if (ended || (seq_before == 4 && f->anim.sequence != 4)) {
            if (f->practice && !f->regen_t) f->spirit = 1000;
            set_action(f, ACT_FALL);
            f->grav = 0.6f;
            air_physics(f);
            return;
        }
        if (f->anim.sequence == 4 && seq_before == 4) { f->grav = 0.6f; air_physics(f); return; }
        move(f); f->y += f->vy;
        return;
    }
    if (f->action == 565) {
        /* 565 (reimu_alternas 3403-3464, variante de la 623): 4 pasos en el suelo; la pose 2 de la
           secuencia 0 salta (vx 10, vy 2, -200 de espíritu, +50 de medidor) y al aterrizar la
           secuencia 1 avanza 10 por paso con el golpe de 450 hasta 250 px del origen; la 8 frena
           0,4 por paso hasta el final */
        if (f->anim.sequence == 0 && f->anim.pose == 2 && f->dash_t == 1 && f->y <= 0 && f->vy < 0) {
            f->y = 0; f->vy = 0; f->vx = 10.0f;
            t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 1);
            f->anim.pose_frame = 1;
            f->hold_t2 = 1;
            move(f);
            return;
        }
        if (f->anim.sequence == 1) {
            animate(f);
            move(f);
            /* sin acertar (505corto 4079-4090): la seq 1 dura 11 pasos y sigue la 2 */
            if (++f->hold_t2 >= 12 && f->move_hits == 0 && f->opponent_action >= ACT_DOWN && f->opponent_action <= ACT_LYING) { t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 2); return; }
            if (f->x >= (float)f->hold_t + 250.0f - 0.001f) t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 8);
            return;
        }
        if (f->anim.sequence == 8) {
            f->vx -= 0.4f;
            if (animate(f)) { set_action(f, ACT_STAND); f->vx = 0; if (f->practice && !f->regen_t) f->spirit = 1000; return; }
            move(f);
            return;
        }
        if (f->anim.sequence >= 2 && f->anim.sequence <= 3) {
            /* fallo: seq 2 y 3 siguen avanzando a 10; al llegar a la 4 salta (y 10, vy 10, gravedad 0,5; vx baja 0,25 por paso) */
            int sq = f->anim.sequence;
            animate(f);
            if (sq == 3 && f->anim.sequence == 4) { f->y = 10.0f; f->vy = 10.0f; f->grav = 0.5f; }
            move(f);
            return;
        }
        if (f->anim.sequence == 4 || f->anim.sequence == 5) {
            if (f->anim.sequence == 5 && f->y <= 0 && f->vy < 0) {
                f->y = 0; f->vx = f->vy = 0;
                t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 6);
                return;
            }
            f->vx -= 0.25f;
            animate(f);
            air_physics(f);
            if (f->anim.sequence == 5 && f->y <= 0) { f->vx = f->vy = 0; t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 6); f->anim.pose_frame = 1; }
            return;
        }
        if (f->anim.sequence == 6) {
            animate(f);
            if (f->anim.sequence != 6) { set_action(f, f->keys[1] > 0 ? ACT_CROUCH : ACT_STAND); f->vx = 0; if (f->practice && !f->regen_t) f->spirit = 1000; }
            return;
        }
        int pb = f->anim.pose;
        int ended = animate(f);
        if (ended) { set_action(f, ACT_STAND); if (f->practice && !f->regen_t) f->spirit = 1000; return; }
        if (f->anim.sequence == 0 && pb == 1 && f->anim.pose == 2) {
            f->dash_t = 1; f->hold_t = (int)f->x;
            f->spirit -= 200; add_card_gauge(f, 50);
            f->vx = 10.0f; f->vy = 2.0f; f->grav = 0.75f;
            move(f); f->y += f->vy;
            return;
        }
        if (f->dash_t == 1) air_physics(f);
        return;
    }
    if (f->action == 510 || f->action == 505) {
        /* 510 (reimu_alternas 6373-6431, variante de la 236): la secuencia 1 (mantener) se salta sin botón; en la pose 2
           de la secuencia 2 (a los 19 pasos) -200 de espíritu, +50 de medidor y salen dos proyectiles 812 a ±20 grados */
        if (++f->dash_t == (f->action == 510 ? 19 : 16)) {
            float b811 = 24.0f + (float)f->card_boost; /* hipótesis: +1 de velocidad por cada 200 de espíritu ya gastado (alternas 8369: 26 con espíritu 800) */
            f->spirit -= 200; add_card_gauge(f, 50);
            if (f->action == 510) {
                spawn_object(f, 812, -20.0f, 114.0f, 96.0f, 15.0f);
                spawn_object(f, 812, 20.0f, 114.0f, 96.0f, 15.0f);
            } else {
                spawn_object(f, 811, -10.0f, 114.0f, 96.0f, b811 - 2.0f);
                spawn_object(f, 811, 0.0f, 114.0f, 96.0f, b811);
                spawn_object(f, 811, 10.0f, 114.0f, 96.0f, b811 - 2.0f);
            }
        }
        if (f->dash_t == (f->action == 510 ? 40 : 47) && f->anim.sequence == 3) { t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 4); return; } /* la 3 dura 11 pasos */
        if (animate(f)) { set_action(f, f->keys[1] > 0 ? ACT_CROUCH : ACT_STAND); if (f->practice && !f->regen_t) f->spirit = 1000; return; }
        if (f->anim.sequence == 1) t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 2);
        return;
    }
    if (f->action == 570) {
        /* 570 (carta 111, w505corto 3510-3596): seq 0 en el suelo; seq 1 salta (vx 12,5 −0,1/paso, vy 14 −0,75/paso);
           seq 2 planea (−200 de espíritu, +50 de medidor; vy −0,25 fija, vx −0,25/paso) 31 pasos; seq 3 cae (vy −0,5/paso,
           vx fija); seq 4 hasta tocar el suelo; seq 5 en el suelo y termina */
        int sq0 = f->anim.sequence;
        if (sq0 == 4 && f->y <= 0 && f->vy < 0) {
            f->y = 0; f->vx = f->vy = 0;
            t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 5);
            return;
        }
        if (sq0 == 2 && ++f->hold_t >= 32) {
            t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 3);
            f->vx -= 0.25f; f->vy = -0.25f; move(f); f->y += f->vy;
            return;
        }
        int ended = animate(f);
        if (sq0 == 5 && (ended || f->anim.sequence != 5)) { set_action(f, f->keys[1] > 0 ? ACT_CROUCH : ACT_STAND); if (f->practice && !f->regen_t) f->spirit = 1000; return; }
        if (sq0 == 0 && f->anim.sequence == 1) { f->vx = 12.5f; f->vy = 14.0f; move(f); f->y += f->vy; return; }
        if (sq0 == 1 && f->anim.sequence == 2) { f->spirit -= 200; add_card_gauge(f, 50); f->hold_t = 1; f->vx -= 0.1f; f->vy = -0.25f; move(f); f->y += f->vy; return; }
        if (f->anim.sequence == 2 && sq0 == 2 && f->anim.pose == 0 && f->anim.pose_frame == 0) {}
        if (f->anim.sequence == 1) { f->vx -= 0.1f; f->vy -= 0.75f; move(f); f->y += f->vy; }
        else if (f->anim.sequence == 2) { f->vx -= 0.25f; move(f); f->y += f->vy; }
        else if (f->anim.sequence == 3 || f->anim.sequence == 4) { f->vy -= 0.5f; move(f); f->y += f->vy; if (f->y < 0) f->y = 0; }
        if (sq0 == 2 && f->anim.sequence != 2) t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 2); /* la 2 se repite */
        return;
    }
    if (f->action == 545) {
        /* 545 (reimu_505corto 3408-3488, variante de la 421): seq 0 (22 pasos) y 1 (5 pasos) en el suelo; en la 2, -200 de
           espíritu y salto a y=160 con vx 5, vy 10, gravedad 0,5; en la 3, +50 de medidor; al acabar la 4, cae (acción 9) */
        int sq0 = f->anim.sequence;
        if (f->anim.sequence >= 2) air_physics(f);
        float kvy = f->vy;
        animate(f);
        if (sq0 == 4 && f->anim.sequence != 4) { set_action(f, ACT_FALL); f->vx = 5.0f; f->vy = kvy; f->grav = 0.5f; if (f->practice && !f->regen_t) f->spirit = 1000; return; }
        if (sq0 == 1 && f->anim.sequence == 2) {
            f->spirit -= 200;
            f->y = 160.0f; f->vx = 5.0f; f->vy = 10.0f; f->grav = 0.5f;
            move(f);
        }
        if (sq0 == 2 && f->anim.sequence == 3) {
            add_card_gauge(f, 50); f->hold_t = 0;
            /* 6 proyectiles 821 (reimu_hechizos6 5794): a 25 con ángulos −30 − 9·k, desde (x anterior, y + 96) + 3·v */
            if (!getenv("NT_NO821")) for (int k = 0; k < 6; k++) for (int i = 0; i < MAX_OBJECTS; i++) if (!f->objs[i].alive) {
                BattleObject *o = &f->objs[i];
                memset(o, 0, sizeof *o);
                int a = -30 - 9 * k;
                o->alive = 1; o->action = 821; o->pseq = 0; o->ang = (float)a; /* sin bonus de nivel: 200 (hechizos6 5811) */
                o->bvx = 25.0f * cos_tab(10 * a) * f->dir; o->bvy = 25.0f * cos_tab(10 * a - 900);
                o->x = f->x - 5.0f * f->dir + 2.0f * o->bvx; o->y = f->y + 96.0f + 2.0f * o->bvy; /* el update de objetos de este paso suma la tercera */
                break;
            }
        }
        if (f->anim.sequence == 3 && ++f->hold_t == 10) t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 4); /* la 3 dura 9 pasos más el de entrada */
        return;
    }
    if (f->action == 550 || f->action == 530) {
        /* 550 (reimu_alternas 4063-4124): estática; a los 5 pasos -200 de espíritu y +50 de medidor */
        if (++f->dash_t == (f->action == 550 ? 5 : 18)) { f->spirit -= 200; add_card_gauge(f, 50); }
        if (f->action == 530 && f->dash_t == 37 && f->anim.sequence == 1) { t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 2); return; } /* seq 1 dura 19 pasos (alternas 5071-5090) */
        int sq0 = f->anim.sequence;
        if (animate(f) || (f->action == 550 && f->anim.sequence != sq0)) { set_action(f, ACT_STAND); if (f->practice && !f->regen_t) f->spirit = 1000; }
        return;
    }
    if (f->action == 525) {
        /* 525 (reimu_alternas 3073-3174): estática; en la pose 7, a los 22 pasos, -200 de espíritu y
           +50 de medidor (nacen los dos orbes 816 junto al rival, que aún no golpean) */
        if (++f->dash_t == 22) { f->spirit -= 200; add_card_gauge(f, 50); }
        /* la secuencia 1 dura 12 pasos, la 2 dura 52 (orbes en vuelo) y luego la 3 hasta el final */
        if (f->dash_t == 39 && f->anim.sequence == 1) { t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 2); return; }
        if (f->dash_t == 91 && f->anim.sequence == 2) { t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 3); return; }
        if (animate(f)) {
            set_action(f, ACT_STAND);
            if (f->practice && !f->regen_t) f->spirit = 1000;
        }
        return;
    }
    if (f->action == 520 || f->action == 521) {
        /* 214B/C (skills 250-297): estático. La secuencia 1 es la de mantener el botón: sin
           mantenerlo dura 1 paso. -200 de espíritu a los 24 pasos, cuando sale la esfera (815,
           aún sin modelar: viaja y estalla en 4 objetos que son los que golpean) */
        if (++f->dash_t == 24) {
            f->spirit -= 200;
            spawn_object(f, OBJ_SEAL, 0.0f, 126.0f, 96.0f, f->action == 520 ? 12.0f : 25.0f);
        }
        if (f->anim.sequence == 1 && !(f->keys[f->action == 520 ? 3 : 4] > 0)) {
            t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 2);
            return;
        }
        if (animate(f) || (f->anim.sequence == 0 && f->dash_t > 20)) {
            set_action(f, f->keys[1] > 0 ? ACT_CROUCH : ACT_STAND); /* con abajo, agachada (n505largo 6031) */
            if (f->practice && !f->regen_t) f->spirit = 1000;
        }
        return;
    }
    if (f->action == 560 || f->action == 561) {
        /* 623B/C (skills 650-718): 12 pasos en el suelo; en la secuencia 1, -200 de espíritu
           y salto vx 4,5, vy 14 (B) o 22,5 (C), gravedad 0,75; la 2 cae en bucle y al tocar el
           suelo pasa a la 3 (17 pasos) y de pie */
        if (f->anim.sequence >= 1 && f->anim.sequence <= 2 && f->y <= 0 && f->vy < 0) {
            f->y = 0; f->vx = f->vy = 0;
            t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 3);
            return;
        }
        int seq_before = f->anim.sequence;
        int ended = animate(f);
        if (ended || (seq_before == 3 && f->anim.sequence != 3)) {
            set_action(f, f->keys[1] > 0 ? ACT_CROUCH : ACT_STAND); /* con abajo pulsado, agachada directa (hechizos6 2523) */
            if (f->practice && !f->regen_t) f->spirit = 1000;
            return;
        }
        if (seq_before == 0 && f->anim.sequence == 1) {
            f->spirit -= 200;
            add_card_gauge(f, 50); /* +50 al saltar el 623 (hechizos6 2467) */
            f->vx = 4.5f; f->vy = f->action == 560 ? 14.0f : 22.5f; f->grav = 0.75f;
            move(f); f->y += f->vy;
            return;
        }
        if (f->anim.sequence >= 1 && f->anim.sequence <= 2) air_physics(f);
        return;
    }
    if (f->action == ACT_3A && f->ch == 1) {
        /* 3A de Sanae: deslizamiento en el suelo (impulso de la tabla) */
        const SanaeImp *si = sanae_imp(f->action);
        if (animate(f) || f->anim.sequence != 0) { set_action(f, ACT_STAND_UP); f->vx = 0; return; } /* al acabar la seq 0 se levanta (sanae_normales 336) */
        float s3 = f->vx;
        if (si && f->anim.pose == si->pose && f->anim.pose_frame == 0) s3 = si->v;
        else if (si && f->anim.pose >= si->pose) s3 -= si->decel;
        f->vx = s3 > 0 ? s3 : 0;
        move(f);
        return;
    }
    if (f->action == ACT_3A) {
        /* secuencia 0 en el suelo; al entrar en la 1, salto vx 10, vy 12, gravedad 0,75; la
           pose final de la 1 dura hasta tocar el suelo y entonces sigue la secuencia 2 */
        int seq_before = f->anim.sequence;
        /* al tocar el suelo pasa a la secuencia 2 deslizando: vx -1,5 por paso (normales 482) */
        if (f->anim.sequence == 1 && f->y <= 0 && f->vy < 0) {
            f->y = 0; f->vy = 0;
            t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 2);
            f->anim.pose_frame = 1; /* el paso de aterrizaje ya cuenta como fotograma de la pose */
            f->vx = f->vx - 1.5f < 0 ? 0 : f->vx - 1.5f;
            move(f);
            return;
        }
        int ended = animate(f);
        if (ended || (seq_before == 2 && f->anim.sequence != 2)) { set_action(f, ACT_STAND); f->vx = 0; return; }
        if (f->anim.sequence == 2) { f->vx = f->vx - 1.5f < 0 ? 0 : f->vx - 1.5f; move(f); return; }
        if (seq_before == 0 && f->anim.sequence == 1) { f->vx = 10; f->vy = 12; f->grav = 0.75f; move(f); f->y += f->vy; return; }
        if (f->anim.sequence == 1) air_physics(f);
        return;
    }
    if (f->action == ACT_5B || f->action == ACT_5C) {
        int seq_before = f->anim.sequence, pose_before = f->anim.pose;
        int ended = animate(f);
        /* 5B: bala al entrar en la secuencia 2, termina al acabar la 3 (la 4 es el bucle de
           mantener B). 5C: una sola secuencia, bala en la pose 8. Coste: 200 de espíritu. */
        if (f->action == ACT_5B) {
            if (f->anim.sequence == 2 && seq_before == 1) f->spirit -= 200;
            /* reimu_basico_objs 1230-1242: una bala al empezar cada pose de la secuencia 2,
               ángulos +10, +5, 0, -5, -10 grados, desde (x + 114, 96) */
            if (f->anim.sequence == 2 && f->anim.pose_frame == 0 && f->anim.pose < 5) {
                static const float ang[5] = {10, 5, 0, -5, -10};
                spawn_object(f, OBJ_AMULET, ang[f->anim.pose], 114.0f, 96.0f, 15.0f);
            }
            if (f->anim.sequence >= 4) ended = 1;
        } else {
            if (f->anim.pose == 8 && pose_before == 7) {
                f->spirit -= 200;
                spawn_object(f, OBJ_HOMING, 0.0f, 48.0f, 100.0f, 10.0f);
            }
            if (f->anim.sequence != 0) ended = 1;
        }
        if (ended) {
            set_action(f, ACT_STAND);
            if (f->practice && !f->regen_t) f->spirit = 1000; /* Práctica: el espíritu se rellena al acabar */
        }
        return;
    }
    /* normales en el aire (reimu_normales): A según la dirección, B y C */
    int airborne_free = (is_jump(f->action) && f->anim.sequence >= 1) || f->action == ACT_FALL;
    if (airborne_free && f->ch == 1 && f->keys[3] == 1) {
        /* habilidades aéreas de Sanae (solo B): 214 → 562 (sanae_skills 2367); 623 → 542 sin medir; 236 sale como j5B */
        static const struct { const char *pat; int act; } sk[] = {{"623X", 542}, {"214X", 562}, {"421X", 522}, {"236X", 502}};
        for (int k = 0; k < 4; k++) {
            uint8_t m = t123_input_match(&f->hist, sk[k].pat, 15, (int8_t)f->dir);
            int sv = f->skill_variant[(sk[k].act - 502) / 20];
            int act = sk[k].act + 5 * sv;
            if (sv && (m == 2 || m == 3) && t123_pattern_variant_count(f->pat, act + (m - 2)) > 0) m = m; /* variante aérea: +2 B, +3 C */
            else if (k >= 2 || m != 2) continue;
            if (m == 2 || m == 3) {
                act += m - 2;
                set_action(f, act);
                f->vy = (f->vy - f->grav) * (act == 542 ? 0.1f : 0.2f); /* 542: 0,1 (sanae_skills 2767) */
                f->vx = 0;
                f->dash_t = 0;
                move(f);
                f->y += f->vy;
                t123_input_history_reset(&f->hist, 0);
                return;
            }
        }
    }
    if (airborne_free && f->ch == 0 && (f->keys[3] == 1 || f->keys[4] == 1)) { /* Sanae: j236B sale como j5B (sanae_skills 1967); sus habilidades aéreas, sin medir */
        /* habilidades en el aire: misma tabla; 421 conserva la acción de suelo (540/541) y
           las demás suman 2 (j214B → 522, j236B → 502) */
        static const struct { const char *pat; int base; } askills[] = {
            {"421X", 540}, {"214X", 522}, {"236X", 502}, {NULL, 0}}; /* sin 623 en el aire (skills 2464) */
        for (int k = 0; k < 4; k++) {
            if (!askills[k].pat) break;
            uint8_t m = t123_input_match(&f->hist, askills[k].pat, 15, (int8_t)f->dir);
            if (m == 2 || m == 3) {
                set_action(f, askills[k].base + (m - 2));
                /* como j5C: vy = (vy - g) × 0,25 y flota (skills 1464); 421 se queda quieta
                   en el aire (skills 2264) */
                if (f->action == 540 || f->action == 541) { f->vx = f->vy = 0; return; }
                f->vy = (f->vy - f->grav) * 0.25f;
                f->vx = 0;
                f->dash_t = 0;
                move(f);
                f->y += f->vy;
                t123_input_history_reset(&f->hist, 0);
                return;
            }
        }
    }
    if (airborne_free && (f->keys[2] == 1 || f->keys[3] == 1 || f->keys[4] == 1)) {
        int a = f->keys[2] == 1 ? (down ? ACT_J2A : fwd ? ACT_J6A : up ? ACT_J8A : ACT_J5A)
              : f->keys[3] == 1 ? (down ? 406 : ACT_J5B) : ACT_J5C;
        if (f->ch == 1 && a == ACT_J5C && fwd && f->kanako <= 0) a = 415; /* j6C de Sanae; con Kanako en juego (+0x89c > 0) sale j5C (sanae_alt104 1556/1678) */
        set_action(f, a);
        if (a == 406) { f->vx = 1.0f; f->vy = -2.5f; move(f); f->y += f->vy; return; } /* j2B (w505corto 4242): vx 1, vy -2,5 fija */
        if (a == ACT_J6A) { f->vx = 0; f->vy = 0; return; } /* j6A se queda quieto 10 pasos */
        if (a == ACT_J5B || a == ACT_J5C || a == 415) {
            /* al entrar: vy = (vy - gravedad) × 0,2 (B) o × 0,25 (C) y avanza; después flota
               con vy constante (normales 1862, 2022) */
            f->vy = (f->vy - f->grav) * ((a == ACT_J5B || f->ch == 1) ? 0.2f : 0.25f); /* Sanae: también 0,2 en j5C (sanae_skills 2167) */
            move(f);
            f->y += f->vy;
            return;
        }
        air_physics(f);
        return;
    }
    if (f->action == 406) {
        /* j2B: flota (vy −2,5) hasta acabar la seq 2; en la 3 cae con −0,35 por paso; al tocar el suelo, seq 8 y termina */
        int sq0 = f->anim.sequence;
        int ended = animate(f);
        if (sq0 == 8) { if (ended || f->anim.sequence != 8) set_action(f, f->keys[1] > 0 ? ACT_CROUCH : ACT_STAND); return; }
        if (f->anim.sequence >= 3) f->vy -= 0.35f;
        move(f); f->y += f->vy;
        /* seq 2: −200 de espíritu al entrar y 5 amuletos 800 cada 3 pasos, desde (66, y + 77,5) a 42,6° hacia abajo
           y 5° más cada uno (w505corto 4255-4267) */
        if (sq0 == 1 && f->anim.sequence == 2) { f->spirit -= 200; f->hold_t = 0; }
        if (f->anim.sequence == 2 && f->hold_t < 15) {
            if (f->hold_t % 3 == 0) spawn_object(f, OBJ_AMULET, -(42.6f + 5.0f * (float)(f->hold_t / 3)), 66.0f, f->y + 77.5f, 15.0f);
            f->hold_t++;
        }
        if (f->y <= 0) { f->y = 0; f->vx = f->vy = 0; t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 8); }
        return;
    }
    if (f->action == ACT_FALL) {
        if (f->y <= 0 && f->vy < 0) { f->vx = f->vy = 0; set_action(f, f->keys[1] > 0 ? ACT_CROUCH : ACT_LAND); return; }
        animate(f);
        air_physics(f);
        return;
    }
    if (f->action == ACT_J5A || f->action == ACT_J2A || f->action == ACT_J6A || f->action == ACT_J8A ||
        f->action == ACT_J5B || f->action == ACT_J5C) {
        if (f->ch == 1 && f->action == ACT_J2A) {
            /* j2A de Sanae (sanae_normales 1236-1294): cae en bucle con la seq 1; al conectar pasa (tras el parón) a la seq 2
               quieta en el aire; en su pose 2 rebota con vx 6, vy 10 y gravedad 0,5; al acabar, a la caída */
            if (f->anim.sequence == 1 && f->hit_landed) { t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 2); f->vx = f->vy = 0; return; }
            int sq = f->anim.sequence;
            int ended = animate(f);
            if (ended || (sq == 2 && f->anim.sequence != 2)) { set_action(f, ACT_FALL); f->grav = 0.5f; air_physics(f); return; }
            if (f->anim.sequence == 2) {
                if (f->anim.pose < 2) return;
                if (f->anim.pose == 2 && f->anim.pose_frame == 0) { f->vx = 6; f->vy = 10; f->grav = 0.5f; move(f); f->y += f->vy; return; }
            }
            air_physics(f);
            return;
        }
        if (f->action == ACT_J2A && f->anim.sequence == 1 && f->y < 100.0f && f->vy < 0) {
            /* j2A: el bucle de la secuencia 1 acaba al bajar de 100 px (normales 1421) */
            t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 2);
            air_physics(f);
            return;
        }
        if (f->action == ACT_J5B && f->anim.sequence == 2 && f->dash_t >= 21) {
            /* j5B mantiene la secuencia 2 (en bucle) 21 pasos (normales 1876-1897) */
            t123_animation_set(&f->anim, f->seqs, (uint16_t)f->seq_count, 3);
            move(f);
            f->y += f->vy;
            return;
        }
        int seq_before = f->anim.sequence;
        int ended = animate(f);
        /* fin: a la caída (9) conservando velocidad y gravedad */
        if (ended || (f->action == ACT_J5B && f->anim.sequence >= 4) || (f->action == ACT_J5C && f->anim.sequence != 0)) {
            if (f->practice && !f->regen_t) f->spirit = 1000;
            set_action(f, ACT_FALL);
            air_physics(f);
            return;
        }
        if (f->action == ACT_J6A) {
            /* poses 0-1 quieto; pose 2: vx 15, vy 5, gravedad 0,35; desde el 2.º paso de la
               pose 3 frena 0,5 por paso hasta 6 */
            if (f->anim.pose < 2) return;
            if (f->anim.pose == 2 && f->anim.pose_frame == 0) { f->vx = 15; f->vy = 5; f->grav = 0.35f; move(f); f->y += f->vy; return; }
            if (f->anim.pose > 3 || (f->anim.pose == 3 && f->anim.pose_frame > 0)) f->vx = f->vx - 0.5f < 6 ? 6 : f->vx - 0.5f;
        } else if (f->action == ACT_J8A) {
            /* pose 2: vx 5, vy 15, gravedad 0,9 */
            if (f->ch == 1 && f->anim.pose == 4 && f->anim.pose_frame == 0) { f->vx = 2; f->vy = 15; f->grav = 0.85f; move(f); f->y += f->vy; return; } /* Sanae: pose 4 (sanae_normales 1553) */
            if (f->ch == 0 && f->anim.pose == 2 && f->anim.pose_frame == 0) { f->vx = 5; f->vy = 15; f->grav = 0.9f; move(f); f->y += f->vy; return; }
        }
        if (f->action == ACT_J5B && f->anim.sequence == 2) {
            /* j5B (normales 1876-1888): desde la secuencia 2, una bala cada 3 pasos, 5 en
               total, a -25, -30, -35, -40 y -45 grados desde (x + 83, y + 115) */
            if (seq_before == 1) { f->dash_t = 0; f->spirit -= 200; }
            if (f->dash_t < 15 && f->dash_t % 3 == 0)
                spawn_object(f, OBJ_AMULET, -25.0f - 5.0f * (f->dash_t / 3), 83.0f, f->y + f->vy + 115.0f, 15.0f);
            f->dash_t++;
        }
        if (f->action == ACT_J6A || f->action == ACT_J8A) {
        } else if (f->action == ACT_J5B) {
            /* flota (vy constante) en las secuencias 0-2; en la 3, gravedad 0,35 desde su 2.º paso */
            if (f->anim.sequence < 3 || seq_before != 3) { move(f); f->y += f->vy; return; }
            f->grav = 0.35f;
        } else if (f->action == ACT_J5C) {
            /* pose 5: amuleto teledirigido desde (x + 62, y + 108) a -10 grados (normales 2039) */
            if (f->anim.pose == 5 && f->anim.pose_frame == 0) {
                f->spirit -= 200;
                spawn_object(f, OBJ_HOMING, -10.0f, 62.0f, f->y + 108.0f, 10.0f);
            }
            /* flota hasta la pose 8; desde su 2.º paso, gravedad 0,6 */
            if (f->anim.pose < 8 || (f->anim.pose == 8 && f->anim.pose_frame == 0)) { move(f); f->y += f->vy; return; }
            f->grav = 0.6f;
        }
        air_physics(f);
        return;
    }
    if (is_ground_attack(f->action)) {
        /* cadena: A tras conectar cancela en el siguiente golpe (reimu_cerca, paso 394) */
        if (f->hit_landed && f->keys[2] == 1) f->chain_buffered = 1;
        if (f->chain_buffered && chain_next(f->action)) {
            set_action(f, chain_next(f->action));
            f->vx = 0;
            return;
        }
        int seq_before = f->anim.sequence;
        /* 6A tiene una segunda secuencia (versión cargada); sin carga termina al acabar la 0 */
        int ended = animate(f) || f->anim.sequence != seq_before;
        if (ended) {
            /* al acabar, el estado neutro sale de la entrada en el mismo paso (reimu_dash 1035:
               f.5A acaba con adelante pulsado y ya camina) */
            int n = f->action == ACT_2A ? (down ? ACT_CROUCHED : ACT_STAND_UP)
                  : down ? ACT_CROUCH : fwd ? ACT_WALK_F : back ? ACT_WALK_B : ACT_STAND;
            if (f->ch == 1 && !down && f->keys[2] >= 1 && f->keys[2] <= 3) n = ACT_5A; /* A pulsado al acabar: 5A en el mismo paso (sanae_603 426) */
            set_action(f, n);
            f->vx = n == ACT_WALK_F ? CP(f)->walk_f : n == ACT_WALK_B ? -CP(f)->walk_b : 0;
            move(f);
            return;
        }
        float s = f->vx;
        const SanaeImp *si = f->ch == 1 ? sanae_imp(f->action) : NULL;
        if (si) {
            /* Sanae: impulso al entrar en una pose y frenada desde el paso siguiente (sanae_normales) */
            if (f->anim.pose == si->pose && f->anim.pose_frame == 0) s = si->v;
            else if (f->anim.pose >= si->pose) s -= si->decel;
        } else if (f->action == ACT_F5A) {
            /* vx = 5 al entrar en la pose 4; desde el segundo paso de la pose 5 frena 1,5 por paso */
            if (f->anim.pose == 4 && f->anim.pose_frame == 0) s = 5.0f;
            else if (f->anim.pose > 5 || (f->anim.pose == 5 && f->anim.pose_frame > 0)) s -= 1.5f;
        } else if (f->action == ACT_6A) {
            /* vx = 20 al entrar en la pose 3; desde el paso siguiente frena 1,5 por paso */
            if (f->anim.pose == 3 && f->anim.pose_frame == 0) s = 20.0f;
            else if (f->anim.pose >= 3) s -= 1.5f;
        }
        f->vx = s > 0 ? s : 0;
        move(f);
        return;
    }
    int next = f->action;
    if (ground_free) {
        if (up) next = fwd ? ACT_JUMP_F : back ? ACT_JUMP_B : ACT_JUMP_UP;
        else if (down) next = ACT_CROUCH;
        else if (fwd) next = ACT_WALK_F;
        else if (back) next = ACT_WALK_B;
        else next = ACT_STAND;
    } else if (crouching) {
        /* al soltar abajo con una dirección pulsada camina directamente (skills 247) */
        if (!down) next = fwd ? ACT_WALK_F : back ? ACT_WALK_B : ACT_STAND_UP;
    } else if (f->action == ACT_STAND_UP && down) {
        next = ACT_CROUCH; /* levantándose, abajo vuelve a agacharse (reimu_usocarta 329) */
    }
    if (next != f->action) {
        set_action(f, next);
    } else {
        int seq_before = f->anim.sequence;
        int ended = animate(f);
        if (ended && f->action == ACT_CROUCH) set_action(f, ACT_CROUCHED);
        else if (ended && (f->action == ACT_LAND || f->action == ACT_STAND_UP)) set_action(f, ACT_STAND);
        else if (is_jump(f->action) && seq_before == 0 && f->anim.sequence == 1) {
            /* despegue al pasar de la secuencia 0 (preparación) a la 1 */
            f->vy = CP(f)->jump_vy;
            f->grav = CP(f)->jump_g;
            f->vx = f->action == ACT_JUMP_F ? CP(f)->jump_vx : f->action == ACT_JUMP_B ? -CP(f)->jump_vx : 0;
            /* salto alto: vy 20 (8D) o 17,5 con vx ±8 (9D/7D), gravedad 0,65 */
            if (f->action == ACT_HJUMP) { f->vy = 20.0f; f->grav = 0.65f; f->vx = 0; }
            if (f->action == ACT_HJUMP_D) { f->vy = 17.5f; f->grav = 0.65f; f->vx = f->fly_ux; }
            move(f);
            f->y += f->vy;
            return;
        }
    }
    if (is_jump(f->action)) {
        if (f->anim.sequence >= 1) {
            /* en los saltos la caída se limita a -20 (salto alto, reimu_d 681) */
            f->vy -= f->grav;
            if (f->vy < -20.0f) f->vy = -20.0f;
            move(f);
            f->y += f->vy;
            if (f->y < 0) f->y = 0;
        }
        return;
    }
    f->vx = f->action == ACT_WALK_F ? CP(f)->walk_f : f->action == ACT_WALK_B ? -CP(f)->walk_b : 0;
    move(f);
}

/* Empuje entre cuerpos (practice_basico, pasos 322-350): cajas de colisión ±20 → centros
   a ≥ 39 px; el contacto se detecta con las posiciones previas y se resuelve con las nuevas,
   a medias. Paredes en x 40 y 1240. */
static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

/* caja del PAT en coordenadas de mundo: x crece a la derecha, h (altura) hacia arriba */
typedef struct { float x0, x1, h0, h1; } WBox;
/* tabla de cosenos del original (0x89c020): 3600 floats en pasos de 0,1° */
static float cos_tab(int i) {
    static float t[3600]; static int ready;
    if (!ready) { int rm = fegetround(); fesetround(FE_TONEAREST); for (int k = 0; k < 3600; k++) t[k] = (float)cos((double)k * 3.14159265358979323846 / 1800.0); fesetround(rm); ready = 1; } /* la tabla del original es la de redondeo al más cercano (cos 240° = −0,5 exacto; n607 3203) */
    return t[((i < 0 ? -i : i)) % 3600];
}
static int ftol_t(double v) { return (int)v; } /* _ftol: trunca hacia 0 */
/* f_004643c0: caja (izq, arriba, der, abajo) girada "a" grados enteros alrededor de (cx, cy); devuelve la AABB */
/* rot (segundo resultado de f_004643c0): dos vectores de lado de la caja girada, por rama (wdeck_vs8 1357: 42° → [14,−13,13,14]) */
static void rot_vec(int L, int U, int R, int D, int a, int out[4]) {
    float s = cos_tab(10 * a), c = cos_tab(10 * a - 900);
    int H = D - U, W = R - L;
    if (s >= 0 && c >= 0) { out[0] = ftol_t((float)H * s); out[1] = -ftol_t((float)H * c); out[2] = ftol_t((float)W * c); out[3] = ftol_t((float)W * s); }
    else if (s >= 0) { out[0] = -ftol_t((float)W * c); out[1] = -ftol_t((float)W * s); out[2] = ftol_t((float)H * s); out[3] = -ftol_t((float)H * c); }
    else if (c >= 0) { out[0] = ftol_t((float)W * c); out[1] = ftol_t((float)W * s); out[2] = -ftol_t((float)H * s); out[3] = ftol_t((float)H * c); }
    else { out[0] = -ftol_t((float)H * s); out[1] = ftol_t((float)H * c); out[2] = -ftol_t((float)W * c); out[3] = -ftol_t((float)W * s); }
}
/* rot por geometría: los dos lados (largo W y ancho H) con los signos que cumplen P + R01 + R23 ≈ Q (Q − P de rot_box),
   perpendiculares, y ordenados con producto cruzado positivo (n607 3202: −135° → [28,−28,74,74]; −60° → [228,−394,34,20]) */
static void rot_vec_geo(int L, int U, int R, int D, int a, const int ob[4], int out[4]) {
    float s = cos_tab(10 * a - 900), c = cos_tab(10 * a);
    float as = s < 0 ? -s : s, ac = c < 0 ? -c : c;
    int W = R - L, H = D - U;
    int m[4] = {ftol_t((float)W * ac), ftol_t((float)W * as), ftol_t((float)H * as), ftol_t((float)H * ac)};
    int dx = ob[2] - ob[0], dy = ob[3] - ob[1], best = 1 << 30;
    for (int sg = 0; sg < 16; sg++) {
        int e[4] = {(sg & 1) ? -m[0] : m[0], (sg & 2) ? -m[1] : m[1], (sg & 4) ? -m[2] : m[2], (sg & 8) ? -m[3] : m[3]};
        int err = abs(e[0] + e[2] - dx) + abs(e[1] + e[3] - dy) + abs(e[0] * e[2] + e[1] * e[3]) / 8;
        if (err < best) {
            best = err;
            if (e[0] * e[3] - e[1] * e[2] >= 0) { out[0] = e[0]; out[1] = e[1]; out[2] = e[2]; out[3] = e[3]; }
            else { out[0] = e[2]; out[1] = e[3]; out[2] = e[0]; out[3] = e[1]; }
        }
    }
}
/* f_00479e10: caja girada del atacante (A, con rot R) contra caja sin girar (B) */
static int rot_hit(const int A[4], const int R[4], const int B0[4]) {
    int B[4] = {B0[0], B0[1], B0[2], B0[3]};
    if (!getenv("NT_NOSORTB")) { if (B[0] > B[2]) { int t = B[0]; B[0] = B[2]; B[2] = t; } if (B[1] > B[3]) { int t = B[1]; B[1] = B[3]; B[3] = t; } } /* defensor con dir −1: la caja de mundo sale con y invertida (n607 3202) */
    if (!((A[1] + R[1] - B[3]) < 0 && (B[1] - R[3] - A[1]) < 0 && (A[0] - B[2]) < 0 && (B[0] - A[2]) < 0)) return 0;
    if ((B[3] - A[1]) * R[0] - (B[2] - A[0]) * R[1] < 0) return 0;
    if ((B[2] - A[0]) * R[3] - (B[1] - A[1]) * R[2] < 0) return 0;
    if ((B[0] - A[2]) * R[3] - (B[3] - A[3]) * R[2] > 0) return 0;
    if ((B[1] - A[3]) * R[0] - (B[0] - A[2]) * R[1] > 0) return 0;
    return 1;
}
static void rot_box(int L, int U, int R, int D, int a, int cx, int cy, int out[4]) {
    float s = cos_tab(10 * a - 900), c = cos_tab(10 * a);
    if (s >= 0 && c >= 0) {
        out[0] = ftol_t((float)(L - cx) * c) - ftol_t((float)(D - cy) * s) + cx; out[1] = ftol_t((float)(L - cx) * s) + ftol_t((float)(D - cy) * c) + cy;
        out[2] = ftol_t((float)(R - cx) * c) - ftol_t((float)(U - cy) * s) + cx; out[3] = ftol_t((float)(R - cx) * s) + ftol_t((float)(U - cy) * c) + cy;
    } else if (s >= 0) {
        out[0] = ftol_t((float)(R - cx) * c) - ftol_t((float)(D - cy) * s) + cx; out[1] = ftol_t((float)(R - cx) * s) + ftol_t((float)(D - cy) * c) + cy;
        out[2] = ftol_t((float)(L - cx) * c) - ftol_t((float)(U - cy) * s) + cx; out[3] = ftol_t((float)(L - cx) * s) + ftol_t((float)(U - cy) * c) + cy;
    } else if (c >= 0) {
        out[0] = ftol_t((float)(L - cx) * c) - ftol_t((float)(U - cy) * s) + cx; out[1] = ftol_t((float)(L - cx) * s) + ftol_t((float)(U - cy) * c) + cy;
        out[2] = ftol_t((float)(R - cx) * c) - ftol_t((float)(D - cy) * s) + cx; out[3] = ftol_t((float)(D - cy) * c) + ftol_t((float)(R - cx) * s) + cy;
    } else {
        out[0] = ftol_t((float)(R - cx) * c) - ftol_t((float)(U - cy) * s) + cx; out[1] = ftol_t((float)(R - cx) * s) + ftol_t((float)(U - cy) * c) + cy;
        out[2] = ftol_t((float)(L - cx) * c) - ftol_t((float)(D - cy) * s) + cx; out[3] = ftol_t((float)(L - cx) * s) + ftol_t((float)(D - cy) * c) + cy;
    }
}
/* f_00464200: caja local → mundo en enteros, con la posición redondeada hacia arriba (frndint con el x87 en +inf) */
static void world_ibox(float x, float y, int dir, const int b[4], int out[4]) {
    int X = (int)ceilf(x), Y = (int)ceilf(y);
    if (dir == 1) { out[0] = X + b[0]; out[2] = X + b[2]; out[1] = b[1] - Y; out[3] = b[3] - Y; }
    else { out[0] = X - b[2]; out[2] = X - b[0]; out[1] = b[3] - Y; out[3] = b[1] - Y; }
}
static int ibox_overlap(const int a[4], const int b[4]) {
    int ax0 = a[0] < a[2] ? a[0] : a[2], ax1 = a[0] < a[2] ? a[2] : a[0], ay0 = a[1] < a[3] ? a[1] : a[3], ay1 = a[1] < a[3] ? a[3] : a[1];
    int bx0 = b[0] < b[2] ? b[0] : b[2], bx1 = b[0] < b[2] ? b[2] : b[0], by0 = b[1] < b[3] ? b[1] : b[3], by1 = b[1] < b[3] ? b[3] : b[1];
    int m = 1; /* solape inclusivo: tocarse cuenta (wdeck_vs4 806: [68,−154,86,−136] golpea a [25,−135,83,−76]) */
    return ax0 < bx1 + m && bx0 < ax1 + m && ay0 < by1 + m && by0 < ay1 + m;
}
/* caja de cuerpo girada (77: el muñeco da vueltas; sanae_hechizos 4228-4230, f_004647d3): la caja del PAT, ya reflejada
   con dir, gira spin·dir grados alrededor de (x, y + 86) en coordenadas de caja (y hacia arriba negativa); se prueba
   contra una caja alineada por ejes con separación de ejes */
static int spun_overlap(const Fighter *t, const T123Box *hb, const int ab[4]) {
    float a = (float)(t->spin * t->dir) * 0.017453292519943295f, c = cosf(a), s = sinf(a);
    float X = ceilf(t->x), Y = ceilf(t->y);
    float l = (float)hb->left, r = (float)hb->right, u = (float)hb->up, dn = (float)hb->down;
    if (t->dir < 0) { float q = l; l = -r; r = -q; }
    float px[4], py[4]; int k = 0;
    for (int i = 0; i < 2; i++) for (int j = 0; j < 2; j++) {
        float x = i ? r : l, y = (j ? dn : u) + 86.0f;
        px[k] = floorf(X + x * c - y * s + 0.5f); py[k] = floorf(-Y + x * s + y * c - 86.0f + 0.5f); k++;
    }
    if (getenv("NT_DBGS")) fprintf(stderr, "spin=%d pos=(%.1f,%.1f) poly=(%.0f,%.0f)(%.0f,%.0f)(%.0f,%.0f)(%.0f,%.0f) ab=[%d,%d,%d,%d]%c", t->spin, t->x, t->y, px[0],py[0],px[1],py[1],px[2],py[2],px[3],py[3], ab[0],ab[1],ab[2],ab[3],10);
    float ax0 = (float)(ab[0] < ab[2] ? ab[0] : ab[2]), ax1 = (float)(ab[0] < ab[2] ? ab[2] : ab[0]);
    float ay0 = (float)(ab[1] < ab[3] ? ab[1] : ab[3]), ay1 = (float)(ab[1] < ab[3] ? ab[3] : ab[1]);
    float mnx = px[0], mxx = px[0], mny = py[0], mxy = py[0];
    for (k = 1; k < 4; k++) { if (px[k] < mnx) mnx = px[k]; if (px[k] > mxx) mxx = px[k]; if (py[k] < mny) mny = py[k]; if (py[k] > mxy) mxy = py[k]; }
    if (mxx < ax0 || mnx > ax1 || mxy < ay0 || mny > ay1) return 0;
    float ex[2] = {px[2] - px[0], px[1] - px[0]}, ey[2] = {py[2] - py[0], py[1] - py[0]};
    for (int e = 0; e < 2; e++) {
        float nx = -ey[e], ny = ex[e];
        float p0 = 1e30f, p1 = -1e30f, q0 = 1e30f, q1 = -1e30f;
        for (k = 0; k < 4; k++) { float v = px[k] * nx + py[k] * ny; if (v < p0) p0 = v; if (v > p1) p1 = v; }
        float bx[4] = {ax0, ax1, ax0, ax1}, by[4] = {ay0, ay0, ay1, ay1};
        for (k = 0; k < 4; k++) { float v = bx[k] * nx + by[k] * ny; if (v < q0) q0 = v; if (v > q1) q1 = v; }
        if (p1 <= q0 || q1 <= p0) return 0; /* separación estricta: tocarse no cuenta (sanae_hechizos 4280) */
    }
    return 1;
}
static WBox world_box(const Fighter *f, const T123Box *b) {
    WBox w;
    if (f->dir > 0) { w.x0 = f->x + b->left; w.x1 = f->x + b->right; }
    else { w.x0 = f->x - b->right; w.x1 = f->x - b->left; }
    w.h0 = f->y - b->down;
    w.h1 = f->y - b->up;
    return w;
}
static int overlap(WBox a, WBox b) { return a.x0 < b.x1 && b.x0 < a.x1 && a.h0 < b.h1 && b.h0 < a.h1; }
/* los proyectiles piden algo de penetración: en reimu_236 859 un solape de 0,75 px no cuenta */
#define PUP_MARGIN 3.0f
static int overlap_obj(WBox a, WBox b) { return a.x0 + 1.0f <= b.x1 && b.x0 + 1.0f <= a.x1 && a.h0 + 1.0f <= b.h1 && b.h0 + 1.0f <= a.h1; }

/* caja de colisión del cuerpo (la primera de la pose; ±20 de pie si la pose no tiene) */
static WBox body_box(const Fighter *f) {
    const T123Pose *p = current_pose(f);
    T123Box def = {-20, -172, 20, -1};
    return world_box(f, p && p->collision_count ? &p->collision[0] : &def);
}

/* Empuje entre cuerpos (practice_basico 322-350, reimu_derribo 217-225): los cuerpos están
   en contacto si sus cajas se solapan en altura y en x quedan a menos de 1 px de separación
   (cajas ±20 → centros a 39). El contacto se mira con las posiciones previas al paso; si
   sigue habiendo solape vertical, el solape en x de las nuevas posiciones se reparte a
   medias (sin volver a mirar la altura). También en el aire (Reimu saltando empuja al muñeco). */
static int bodies_touch(const Fighter *a, const Fighter *b) {
    WBox x = body_box(a), y = body_box(b);
    return x.h0 < y.h1 && y.h0 < x.h1 && x.x0 + 1.0f <= y.x1 + 0.001f && y.x0 + 1.0f <= x.x1 + 0.001f;
}

/* el que estaba contra la pared se acerca al otro más rápido de lo que el otro le empuja: los dos se mueven
   y quedan solapados ese paso (cerca 1141: P2 a 5 contra el P1 a 3,5); si no, el otro no puede meterse */
static int pinned_escapes(const Fighter *p1, const Fighter *p2, const int at_wall0[2]) {
    const Fighter *w = at_wall0[1] ? p2 : p1, *o = at_wall0[1] ? p1 : p2;
    float toward = w->x > o->x ? -1.0f : 1.0f; /* sentido del pegado hacia el otro */
    float vw = w->vx * (float)w->dir * toward, vo = -o->vx * (float)o->dir * toward;
    return vw > 0 && vw > vo;
}
static void resolve_push(Fighter *p1, Fighter *p2) {
    WBox a = body_box(p1), b = body_box(p2); /* la altura solo cuenta antes del paso */
    int p1_left = p1->x <= p2->x;
    float pen = p1_left ? a.x1 - b.x0 - 1.0f : b.x1 - a.x0 - 1.0f;
    if (pen <= 0) return;
    float half = pen * 0.5f;
    /* contra la pared el que está pegado no se mueve y el otro se lleva todo el empuje
       (normales 589: Reimu queda a 39 px del muñeco en la pared) */
    Fighter *l = p1_left ? p1 : p2, *r = p1_left ? p2 : p1;
    if (l->x <= 40.0f) { r->x += pen; return; }
    if (r->x >= 1240.0f) { l->x -= pen; return; }
    p1->x += p1_left ? -half : half;
    p2->x += p1_left ? half : -half;
}

/* golpes máximos por movimiento: los fija el código del personaje, no el PAT (2A de Reimu
   tiene 9 poses con caja de ataque y golpea 6 veces; la wiki dice "6 hits") */
static int max_hits(int action) { return action == ACT_2A ? 6 : action == 614 ? 2 : 1; } /* 614: patada de dos golpes (hechizos5 3316 y 3337) */

static int pat_short(const T123Pose *p, int i) { return (int16_t)(p->raw40[i * 2] | p->raw40[i * 2 + 1] << 8); }

/* Impacto cuerpo a cuerpo (reimu_cerca): golpe en el mismo paso en que empieza la pose
   activa; los dos se congelan hitstop-1 pasos más. Daño = base * tasa (truncado); la tasa
   del combo baja de forma ADITIVA (1 - proración) por golpe, y 0,01 más en el primero:
   2A 100/96/93/90/87/84, 5A>5AA>5AAA 200/194/427. Reacción por el nivel del golpe (campo
   18 del bloque de impacto): 1 → 50, 2 → 57; retroceso vx -15. */
/* daño, tasa del combo y reacción del defensor según el bloque de impacto */
/* bono de daño de lo lanzado con carta de habilidad (x1,1: reimu_hechizos 3133, 429 en vez de
   390): lo fija quien llama (golpe propio o proyectil, que lo hereda al nacer) */
static int hit_boost;
static int self_hit; /* golpe de un objeto propio (hitsAll): sin el factor de vida (sanae_603 6965: 115 + 112) */
static void apply_hit(const T123Pose *p, Fighter *d, Fighter *a) {
    if (getenv("NT_DBG13") && d->step >= 4717 && d->step <= 4720) fprintf(stderr, "AH st=%d a.act=%d dmg=%d lv=%d f0=%d%c", d->step, a->action, p->damage, pat_short(p, 18), pat_short(p, 0), 10);
    if (getenv("NT_DBG13") && d->step >= 4717 && d->step <= 4720) for (int i = 0; i < MAX_OBJECTS; i++) if (a->objs[i].alive) fprintf(stderr, "  obj %d (%.1f,%.1f) age=%d hits=%d%c", a->objs[i].action, a->objs[i].x, a->objs[i].y, a->objs[i].age, a->objs[i].hits, 10);
    { /* guardia (f_0047c590 con f_00469f70), provisional: ataque sin el bit 0x10 de +0x50, pose del defensor con el 0x10 de +0x4c,
         atrás pulsado y en el suelo → 0x96 + campo 19 (de pie) o 0x9a + campo 19 (agachado), sin daño (deck_vs 1572: 305 → 151, vx −10) */
      const T123Pose *gp = current_pose(d);
      if (d->puppet && d->pend.valid && d->pend.action >= 150 && d->pend.action <= 159) { add_card_gauge(a, pat_short(p, 11) / 2); d->guarded = 1; return; } /* el rival fantasma se cubre (deck_vs 2016: +20 en vez de +40) */
      if (!getenv("NT_NOGUARD") && gp && !(p->attack_flags & 0x10) && (gp->flags & 0x10) && d->keys[0] * d->dir < 0 && d->y <= 0.0f) {
          add_card_gauge(a, pat_short(p, 11) / 2);
          if (getenv("NT_DBGL")) { fprintf(stderr, "grd"); for (int q = 0; q < 24; q++) fprintf(stderr, " %d", pat_short(p, q)); fputc(10, stderr); }
          set_action(d, (d->keys[1] > 0 ? 0x9a : 0x96) + pat_short(p, 19));
          { int ga = d->action >= 0x9a ? d->action - 0x9a : d->action - 0x96; d->vx = ga == 1 ? -10.0f : ga == 2 ? -13.0f : ga <= 0 ? -8.0f : -16.0f; } d->vy = 0; /* la vx la pone la acción: 151 −10, 152 −13 (deck_vs 1572, 2171); 150 y 153 sin medir */
          d->guarded = 1;
          return;
      }
      d->guarded = 0; }
    add_card_gauge(a, pat_short(p, 11)); /* al golpear: campo 11 del bloque de impacto */
    /* Daño (función 0x463f50 del original, leída para entender la fórmula): multiplicador
       en float = ataque × defensa (1 por ahora) × tasa del combo × factor de vida, donde el
       factor es 0,7 + 0,3 × vida/vida máxima si la vida no está llena. Daño = base × mult,
       truncado. Después la tasa se multiplica por la proración del golpe (‰). Cuadra con
       2A, la cadena de A y 5C en todas las trazas. Faltan los modificadores de clima, cartas
       y los bits de +0x4ad (0,8 / 0,85 / 0,925), que en estas trazas no se activan. */
    float mult = d->combo_rate;
    /* el factor de vida usa la vida del principio del paso: dos amuletos de 236 en el mismo
       paso hacen 200 + 190 (reimu_236 593) */
    if (d->hp_start < 10000 && !self_hit) mult = (float)(mult * ((double)d->hp_start / 10000.0 * 0.30000001192092896 + 0.699999988079071));
    for (int bit = 1; bit <= 4; bit <<= 1) if (d->combo_flags & bit) mult = (float)(mult * 0.800000011920929);
    if (d->combo_hits == 0) a->atk_bits = 0;
    if (a->atk_bits & 8) mult = (float)(mult * 0.8500000238418579);
    if (a->atk_bits & 16) mult = (float)(mult * 0.925000011920929);
    /* los amuletos (nivel 13/14) contra un rival que ya vuela hacen un 20 % menos: con los
       mismos datos, 302 en lugar de 378 (reimu_hechizos2 4425); sin explicar */
    { int lv = pat_short(p, 18);
      if ((lv == 13 || lv == 14) && pat_short(p, 14) == 0 && (is_launched(d->action) || d->y > 0.0f) && pat_short(p, 13) > 0) (void)0; }
    /* segundo golpe de la patada del 214 sobre un rival ya lanzado (reimu_hechizos5 3337: 891 en lugar de 1114) */
    if ((a->action == 614) && is_launched(d->action) && d->combo_hits >= 1) mult = (float)(mult * 0.800000011920929);
    if (hit_boost) mult = (float)(mult * (1.0f + 0.1f * (float)hit_boost)); /* nivel de la habilidad: +10 % por nivel (505largo 4157: nivel 2, ×1,2) */
    /* contraataque (f_0047aa50, 0047ab84-0047ac3f): la pose del defensor tiene el bit 0x40 de +0x4c y el ataque el 0x400 de +0x50.
       Sube un nivel la reacción (máximo 3). Daño ×4/3 provisional: cuadra con deck_vs 1388 (400 → 461), multiplicador sin localizar */
    const T123Pose *dpz = current_pose(d);
    int counter = !getenv("NT_NOCOUNTER") && dpz && (dpz->flags & 0x40) && (p->attack_flags & 0x400);
    d->counter_hit = counter;
    if (pat_short(p, 18) == 15 && (is_launched(d->action) || d->y > 0.0f) && !getenv("NT_OLD15")) mult = (float)(mult * 0.800000011920929); /* bala 800 contra un rival en el aire: ×0,8 (deck_vs 2534) */
    int base_dmg = counter ? p->damage * 4 / 3 : p->damage; /* contraataque: base ×4/3 truncada antes del resto (1388: 533 × 0,866 = 461; 1836: 533 × 0,760 = 404) */
    int damage = (int)((double)base_dmg * mult);
    d->hp -= damage;
    { int lk = d->gauge_lock; if (lk < 100000) d->gauge_lock = 0; add_card_gauge(d, damage / 20); d->gauge_lock = lk; } /* el bloqueo de después del hechizo no frena lo que gana el que recibe (sanae_603 6958) */ /* el que recibe gana daño/20 (reimu_normales_cards: 600 → 30, 151 → 7) */
    /* el original guarda la tasa en float con el x87 redondeando hacia +infinito
       (docs/X87_MODE.md): 0,95 → 0,95000005, y 200 × eso da 190 (reimu_236 593) */
    {
        double nr = (double)d->combo_rate * (pat_short(p, 1) / 1000.0);
        float fr = (float)nr;
        if ((double)fr < nr) { uint32_t b; memcpy(&b, &fr, 4); b++; memcpy(&fr, &b, 4); } /* siguiente float (positivo) */
        d->combo_rate = fr;
    }
    /* tras golpear, el defensor acumula bits del golpe; 2C
       (flags de ataque 0x00020000) hace que los siguientes valgan ×0,8 (normales 1069: 151, no 188).
       Hipótesis: el bit exacto del original (frameData+0x49) falta por confirmar. */
    if (p->attack_flags & 0x00020000u) d->combo_flags |= 1;
    d->combo_hits++;
    int level = pat_short(p, 18);
    /* la recuperación va después de la prueba de golpes (00482846 tras 00482838): con parón no se hace (f_0046a330 sale si +0x196 > 0) */
    if (d->regen_undo > 0) d->spirit -= d->regen_undo; else if (d->regen_undo < 0) d->spirit_wait++;
    d->regen_undo = 0;
    if (getenv("NT_DBGL")) { fprintf(stderr, "lvl hp=%d d->act=%d lv=%d", d->hp, d->action, level); for (int q = 0; q < 24; q++) fprintf(stderr, " %d", pat_short(p, q)); fputc(10, stderr); }
    /* los niveles 13 y 14 solo son reacciones de bala con el campo 14 a 0; con él puesto
       lanzan como cualquier golpe fuerte (esfera 858 del hechizo 208: 13 y 71/71 → 71,
       reimu_usocarta 1905) */
    if (pat_short(p, 14) != 0 && level >= 13) level = 3;
    /* contra un rival que ya vuela, los golpes de bala (niveles 13 y 14) lo lanzan con la
       reacción del campo 13 y las velocidades de los campos 15 y 16 (810 contra el 72:
       reimu_hechizos2 4425, acción 71 con vx -8 y vy 8) */
    int air_hit = 0;
    d->untech = pat_short(p, 4); d->untech_on = a->ch == 1; /* campo 4 = untech (SokuLib CharacterFrameData); de momento solo con golpes de Sanae */
    if (d->action == 76 && !getenv("NT_OLDDIR")) d->dir = a->x < d->x ? -1 : 1; /* tras darse la vuelta en el 76, el golpe lo vuelve a poner mirando al atacante (sanae_603 442) */
    if ((level == 13 || level == 14 || (level == 15 && !getenv("NT_OLD15")) || (!getenv("NT_OLDAIR") && (d->action == 76 || d->action == 77))) && (is_launched(d->action) || d->y > 0.0f) && pat_short(p, 13) > 0) { level = 3; air_hit = 1; } /* 76 en el aire: reacción del campo 13 (sanae_603 432) */ /* 15 (bala 800) en el aire también lanza (deck_vs 2534) */
    if (level == 14) {
        /* 5C (reimu_basico_objs 1354): acción 58, vx -20 */
        set_action(d, ACT_HIT_HOMING);
        d->vx = -20.0f;
        d->vy = 0;
    } else if (level == 13) {
        /* bala (reimu_basico_objs 1236): acción 51, vx -20, +3 por paso */
        set_action(d, ACT_HIT_BULLET);
        d->vx = -20.0f;
        d->vy = 0;
    } else if (level == 15 && pat_short(p, 14) == 0 && !air_hit) {
        /* objeto 800 de Sanae (nivel 15): acción 57, vx -15 (deck_vs 804) */
        set_action(d, ACT_HIT_MID);
        d->vx = -15.0f;
        d->vy = 0;
    } else if (level >= 3 && pat_short(p, 14) == 0 && !air_hit) {
        /* nivel 3 con el campo 14 a 0: golpe fuerte en el suelo, acción 52,
           vx -25 y +3 por paso (66A, normales 591) */
        { int lvc = pat_short(p, 19) + (d->counter_hit ? 1 : 0); if (lvc > 3) lvc = 3;
          set_action(d, getenv("NT_OLDREACT") ? ACT_HIT_HEAVY : ((p->attack_flags & 1) ? 0x38 : 0x32) + lvc); } /* 0x32 + campo 19 (+1 en contraataque): deck_vs 1388 → 53 */
        d->vx = (d->action == 0x33) ? -20.0f : (d->action == 0x34 || d->action == 0x35 || getenv("NT_OLD57")) ? -25.0f : -15.0f; /* 51 sale con −20 (hechizos6 5811); 57 con −15 (sanae_alt104 894) */
        d->vy = 0;
    } else if (level >= 3 || pat_short(p, 14) != 0) {
        /* lanzamiento (6A, reimu_cerca paso 1124): acción 74 con las velocidades del bloque de
           impacto (campos 15 y 16, en centésimas) */
        /* la acción de la reacción va en el campo 13 (6A: 74, 3A: 77, j2A: 73, j8A: 71) */
        /* campo 14 distinto de 0: lanzamiento con la reacción del campo 13 (6A 74, 623C 71) */
        int react = pat_short(p, 13) > 0 ? pat_short(p, 13) : ACT_LAUNCHED;
        set_action(d, react);
        d->launch_action = react;
        d->launch_vx = pat_short(p, 15) / 100.0f;
        d->vx = -pat_short(p, 15) / 100.0f;
        d->vy = pat_short(p, 16) / 100.0f;
        /* lanzado contra la pared en la que ya está (alternas 8072): pasa directo al rebote 78 */
        if (react == ACT_LAUNCHED && ((d->x >= 1240.0f && d->vx * d->dir > 0) || (d->x <= 40.0f && d->vx * d->dir < 0))) d->wall_hit = 1;
    } else if (!getenv("NT_OLDREACT")) {
        /* f_0047aa50 (0047accd-0047ad05): en el suelo, 0x38 + campo 19 si el ataque tiene el bit 1 de +0x50, si no 0x32 + campo 19 */
        int lvc = pat_short(p, 19) + (d->counter_hit ? 1 : 0); if (lvc > 3) lvc = 3;
        int react = ((p->attack_flags & 1) ? 0x38 : 0x32) + lvc;
        set_action(d, react);
        d->vx = react == 0x33 ? -20.0f : (react == 0x34 || react == 0x35) ? -25.0f : -15.0f; /* la vx la pone la acción al empezar: 51 −20, 52-53 −25, el resto −15 */
        d->vy = 0;
    } else {
        set_action(d, level >= 2 ? ACT_HIT_MID : ACT_HIT_LIGHT);
        d->vx = -15.0f;
        d->vy = 0;
    }
    /* KO (fuera de Práctica): el golpe que deja la vida a 0 siempre derriba (lanzado y luego tumbado, sin levantarse) */
    if (!d->practice && d->hp <= 0 && !d->puppet) {
        d->hp = 0;
        if (!is_launched(d->action)) {
            set_action(d, ACT_LAUNCHED);
            d->launch_action = ACT_LAUNCHED;
            d->launch_vx = 8.0f;
            d->vx = -8.0f; d->vy = 12.0f;
        }
        d->ko = 1;
    }
}

static int try_hit(Fighter *a, Fighter *d, int defender_updated) {
    hit_boost = a->card_boost;
    const T123Pose *p = current_pose(a);
    if (!p || !p->attack_count) return 0;
    int key = a->anim.sequence * 256 + a->anim.pose;
    if (a->hit_pose == key) return 0;
    if (a->move_hits >= max_hits(a->action)) return 0;
    if (d->untech_on && d->untech <= 0 && is_launched(d->action) && !getenv("NT_NOUNTECH")) return 0; /* sin untech, el lanzado en el aire ya no recibe golpes (sanae_603 467) */
    if (!getenv("NT_NO825")) {
        /* 825:3 de Sanae: víctima con cajas de defensa a medida (lista +0x44 del gestor; wdeck_vs19 1896). Si el ataque las toca,
           el atacante se lleva su parón (f_0047ce20 → f_0047c990 → f_0047b660), sin daño */
        static const float hb[3][2] = {{60, 130}, {130, 60}, {110, 110}};
        for (int k = 0; k < MAX_OBJECTS; k++) {
            const BattleObject *o = &d->objs[k];
            if (!o->alive || o->action != 825 || o->pseq != 3) continue;
            int hit = 0;
            for (unsigned i = 0; i < p->attack_count && !hit; i++) {
                WBox ab = world_box(a, &p->attack[i]);
                for (int j = 0; j < 3 && !hit; j++) { WBox vb = {o->x - hb[j][0], o->x + hb[j][0], o->y - hb[j][1], o->y + hb[j][1]}; hit = overlap(ab, vb); }
            }
            if (hit && a->v825_key != key + 1 + a->action * 65536) { a->v825_key = key + 1 + a->action * 65536; a->hitstop = p->hit_stop ? p->hit_stop - 1 : 0; break; }
        }
    }
    const T123Pose *dp = current_pose(d);
    if (!dp) return 0;
    if (is_launched(d->action) && d->y <= 0.0f && d->vy <= 0.0f && d->vx == 0.0f) return 0; /* ya aterrizó y pasa a 97 en este paso: no se le golpea (505corto 4079) */
    int hit = 0;
    for (unsigned i = 0; i < p->attack_count && !hit; i++)
        for (unsigned j = 0; j < dp->hurt_count && !hit; j++)
            hit = overlap(world_box(a, &p->attack[i]), world_box(d, &dp->hurt[j]));
    if (!hit) return 0;
    a->hit_pose = key;
    a->move_hits++;
    a->hit_landed = 1;
    apply_hit(p, d, a);
    d->melee_hit = 1; /* el empuje contra la pared al atacante solo se da en golpes cuerpo a cuerpo */
    /* el atacante ya se actualizó este paso: queda congelado hitstop-1 pasos más; el
       defensor, si aún no se actualizó, se congela desde este mismo paso */
    a->hitstop = p->hit_stop ? p->hit_stop - 1 : 0;
    d->hitstop = defender_updated ? pat_short(p, 8) - 1 : pat_short(p, 8);
    return 1;
}

/* objetos: avanzan después de los dos personajes y golpean con su posición nueva; el
   defensor ya se actualizó, así que su parón es el del campo 8 menos 1 (golpe en 1247, se
   mueve en 1257). Las balas no congelan a quien las lanzó. */
/* postura del rival con la que comprueban los proyectiles: en el último paso del despertar (199, pose 5)
   ya cuenta como de pie (acción 3, pose 0: reimu_hechizos2 4129, hechizos4 2861) y, si predict, la que
   tendrá tras avanzar su animación en este paso (hechizos2 7488) */
static const T123Pose *target_pose(Fighter *d, int predict) {
    const T123Pose *dp = d->pre_pose;
    if (d->action == 199 && d->anim.pose == 5 && dp && !dp->hurt_count) {
        const T123Move *wm = t123_pattern_move(d->pat, 3, 0);
        if (wm && wm->sequence.count) return &wm->poses[0];
    }
    if (predict && d->hitstop <= 0 && d->seq_count && !d->timestop) {
        T123Animation tmp = d->anim;
        t123_animation_tick(&tmp, d->seqs, (uint16_t)d->seq_count);
        const T123Move *dm = t123_pattern_move(d->pat, d->action, tmp.sequence);
        if (dm && tmp.pose < dm->sequence.count) dp = &dm->poses[tmp.pose];
    }
    return dp;
}

/* pose del defensor para los objetos: la actual, y si el lanzado (71/72/74) va a pasar de la seq 1 a la 2 en su
   actualización de este paso (vy < 2), ya la seq 2 (hechizos6 7532, wsk 1007) */
static const T123Pose *obj_target_pose(Fighter *d) {
    const T123Pose *sv = d->pre_pose; d->pre_pose = current_pose(d);
    const T123Pose *dp = target_pose(d, 0);
    d->pre_pose = sv;
    if (d->hitstop <= 0 && (d->action == 71 || d->action == 72 || d->action == 74) && d->anim.sequence == 1 && d->vy < 1.999f) {
        const T123Move *lm = t123_pattern_move(d->pat, d->action, 2);
        if (lm && lm->sequence.count) dp = &lm->poses[0];
    }
    return dp;
}

/* 0: todo menos los proyectiles 850; 1: solo los 850, que el original mueve y hace golpear
   cuando los dos personajes ya se han actualizado (reimu_hechizos2 4129-4154) */
/* probado: moverlos tras actualizar a los dos personajes rompe el golpe de reimu_hechizos2 4129 (vida del muñeco),
   así que de momento van con el resto (STAR_POST 0) */
#define STAR_POST 0
static int star_mode;
/* graze (gz_marisa1/2, gz_yuyuko): si la pose del que recibe tiene el flag 0x400 y el ataque es rozable (0x400000), la
   bala no golpea y sigue viva (collisionType 6); no cambia espíritu ni medidor */
static int obj_grazed(Fighter *d, const T123Pose *p) {
    if (getenv("NT_NOGRAZE")) return 0;
    const T123Pose *dp = current_pose(d);
    if (!dp || !p || !(dp->flags & 0x400) || !(p->attack_flags & 0x400000)) return 0;
    d->graze_fx = 8; /* para el efecto y el sonido */
    return 1;
}
static void update_objects(Fighter *owner, Fighter *d, int defender_updated) {
    /* pilar de 2C: un segmento cada 5 pasos, cada uno 105 px más alto, aunque el golpe ya
       haya terminado (normales 1064-1109) */
    if (!star_mode && owner->pillar_left > 0 && owner->pillar_timer-- <= 0) {
        float saved = owner->x;
        owner->x = owner->pillar_x;
        spawn_object(owner, OBJ_PILLAR, 90.0f, 0.0f, 105.0f * (10 - owner->pillar_left), 5.0f);
        owner->x = saved;
        owner->pillar_left--;
        owner->pillar_timer = 4;
    }
    const T123Pose *pred811 = target_pose(d, 1);
    int pup_hit_done = 0; /* el rival fantasma golpea con un objeto por paso como mucho (deck_vs 804-806) */
    for (int i = 0; i < MAX_OBJECTS; i++) {
        BattleObject *o = &owner->objs[i];
        if (!o->alive) continue;
        if ((STAR_POST && o->action == OBJ_STAR) != (star_mode == 1)) continue;
        hit_boost = o->boost;
        if (owner->puppet) {
            /* objeto del rival fantasma: golpea una vez con los datos de su pose (seq, pose de la traza) */
            /* vuelve a golpear al acabar el parón del defensor: cada 4 pasos con parón 5 (deck_vs 334, 338, 342, 346) */
            if (getenv("NT_DBG7") && d->hp == 152 && o->action == 800 && o->x < 70) fprintf(stderr, "p7 o=(%.2f,%.2f) seq=%d cd=%d hits=%d done=%d%c", o->x, o->y, o->pseq, o->cooldown, o->hits, pup_hit_done, 10);
            if (o->cooldown > 0) { o->cooldown--; continue; }
            if (o->hits >= (o->action == 805 ? 4 : o->action == 800 && getenv("NT_H800") ? atoi(getenv("NT_H800")) : 1)) continue; /* 805: 4 golpes (deck_vs 334-346); el resto, uno hasta que haya datos */
            if (o->action == 805 && o->pseq != 4) continue; /* solo la cabeza rápida (secuencia 4) golpea */
            /* los proyectiles 805 de secuencia 4 (la cabeza rápida) golpean con la caja de la secuencia 0 (deck_vs 334, 606) */
            const T123Move *pm = t123_pattern_move(owner->pat, o->action, (unsigned)(((o->action == 805 && o->pseq == 4) || (o->action == 800 && o->pseq == 3 && getenv("NT_S3"))) ? 0 : o->pseq));
            const T123Pose *dp = target_pose(d, getenv("NT_TP1") ? 1 : 0);
            if (!pm || (unsigned)o->ppose >= pm->sequence.count || !dp) continue;
            const T123Pose *p = &pm->poses[((o->action == 805 && o->pseq == 4) || (o->action == 800 && o->pseq == 3 && getenv("NT_S3"))) ? 0 : o->ppose]; /* NT_S3: la 800 al pasar a la seq 3 conserva la caja de la seq 0 un paso más (wdeck_vs2 807) */
            int nb800 = o->action == 800 && !getenv("NT_OLDBOX");
            int cb806 = o->action == 806 && o->pseq == 4 && !getenv("NT_NO806"); /* caja a medida +0x1b0: ±58 sin giro (wdeck_vs13 1388) */
            if (cb806) {
                int hh = 36 + (2 * o->page + 2) / 3; /* medio lado: 36 + techo(2·edad/3), edad desde que aparece (wdeck_vs12-14: 56..61 en 1385-1392, nace en 1355) */
                int lb[4] = {-hh, -hh, hh, hh}, ob[4], hit = 0;
                world_ibox(o->x, o->y, owner->dir, lb, ob);
                for (unsigned j = 0; j < dp->hurt_count && !hit; j++) {
                    const T123Box *hb = &dp->hurt[j];
                    int hl[4] = {hb->left, hb->up, hb->right, hb->down}, hw[4];
                    world_ibox(d->x < 40.0f ? 40.0f : d->x > 1240.0f ? 1240.0f : d->x, d->y, d->dir, hl, hw);
                    hit = ibox_overlap(ob, hw);
                }
                if (!hit) continue;
            if (obj_grazed(d, p)) continue; /* graze */
                if (getenv("NT_DBG6")) fprintf(stderr, "h806 hp=%d o=(%.2f,%.2f) ob=[%d,%d,%d,%d] d=(%.1f,%.1f) act=%d pose=%d%c", d->hp, o->x, o->y, ob[0], ob[1], ob[2], ob[3], d->x, d->y, d->action, d->anim.pose, 10);
                apply_hit(p, d, owner);
                d->melee_hit = 0;
                d->hitstop = pat_short(p, 8) ? (defender_updated ? pat_short(p, 8) - 1 : pat_short(p, 8)) : 0;
                if (!d->hitstop && !defender_updated) d->just_hit = 1;
                o->hits++;
                d->x = d->step_x0; d->y = d->step_y0;
                continue;
            }
            if (!p->attack_count && !(nb800 && o->cbv)) continue;
            WBox ab = {o->x + p->attack[0].left * (owner->dir > 0 ? 1.0f : -1.0f), 0, 0, 0};
            /* caja de ataque en el mundo: se refleja según hacia dónde mire el objeto */
            float l = p->attack[0].left, r = p->attack[0].right;
            if (owner->dir < 0) { float t = l; l = -r; r = -t; }
            { float mg = (o->action == 800 && getenv("NT_MG")) ? (float)atof(getenv("NT_MG")) : PUP_MARGIN; ab.x0 = o->x + l - mg; ab.x1 = o->x + r + mg; } ab.h0 = o->y - p->attack[0].down; ab.h1 = o->y - p->attack[0].up;
            int hit = 0;
            if (o->action == 800 && !getenv("NT_OLDBOX")) {
                /* balas 800 de Sanae: caja del PAT girada con el ángulo de su velocidad (f_004643c0) y pasada a mundo como el
                   original (f_00464200); cajas de cuerpo de Reimu igual, sin girar; solape estricto (wdeck_vs2 805-809) */
                int prevb = getenv("NT_PREVBOX") != NULL;
                float ux = prevb && o->bvalid ? o->bvx : o->ux, uy = prevb && o->bvalid ? o->bvy : o->uy;
                int a = (int)(-atan2f(uy, ux) * 57.29577951308232f);
                int lb[4], ob[4];
                if (getenv("NT_DBG7") && d->hp == 152) fprintf(stderr, "s7 o=(%.2f,%.2f) seq=%d pose=%d ac=%u hits=%d%c", o->x, o->y, o->pseq, o->ppose, p->attack_count, o->hits, 10);
                if (!p->attack_count) { memcpy(ob, o->cb, sizeof ob); p = (const T123Pose *)o->cpose; goto nb_have; } /* caja vieja: el original no la recalcula (wdeck_vs3 806) */
                rot_box(p->attack[0].left, p->attack[0].up, p->attack[0].right, p->attack[0].down, a, 0, 0, lb);
                world_ibox(prevb && o->bvalid ? o->bx : o->x, prevb && o->bvalid ? o->by : o->y, owner->dir, lb, ob);
                memcpy(o->cb, ob, sizeof ob); o->cbv = 1; o->cpose = p;
                nb_have:
                for (unsigned j = 0; j < dp->hurt_count && !hit; j++) {
                    const T123Box *hb = &dp->hurt[j];
                    int hl[4] = {hb->left, hb->up, hb->right, hb->down}, hw[4];
                    world_ibox(d->x < 40.0f ? 40.0f : d->x > 1240.0f ? 1240.0f : d->x, d->y, d->dir, hl, hw); /* el original ya ha pegado al defensor a la pared (wdeck_vs12 1362) */
                    if (getenv("NT_OLDROT")) hit = ibox_overlap(ob, hw);
                    else { int rv[4]; rot_vec(p->attack[0].left, p->attack[0].up, p->attack[0].right, p->attack[0].down, a, rv); hit = rot_hit(ob, rv, hw); if (getenv("NT_DBG5") && hit) fprintf(stderr, "rh hp=%d o=(%.2f,%.2f) a=%d A=[%d,%d,%d,%d] R=[%d,%d,%d,%d] B=[%d,%d,%d,%d] lb=%d,%d,%d,%d""%c", d->hp, o->x, o->y, a, ob[0], ob[1], ob[2], ob[3], rv[0], rv[1], rv[2], rv[3], hw[0], hw[1], hw[2], hw[3], p->attack[0].left, p->attack[0].up, p->attack[0].right, p->attack[0].down, 10); }
                }
            } else
            for (unsigned j = 0; j < dp->hurt_count && !hit; j++) hit = overlap(ab, world_box(d, &dp->hurt[j]));
            if (!hit || (pup_hit_done && !getenv("NT_MULTI") && !(o->action == 800 && !getenv("NT_OLDBOX")))) continue;
            pup_hit_done = 1;
            if (getenv("NT_DBG")) fprintf(stderr, "puphit hp=%d act=%d x=%.1f y=%.1f\n", d->hp, o->action, o->x, o->y);
            apply_hit(p, d, owner);
            d->melee_hit = 0;
            d->hitstop = pat_short(p, 8) ? (defender_updated ? pat_short(p, 8) - 1 : pat_short(p, 8)) : 0;
            if (!d->hitstop && !defender_updated) d->just_hit = 1;
            if (o->action == 805) d->combo_flags |= 1; /* las bolas de Sanae reducen los golpes siguientes del combo a ×0,8 (deck_vs 338: 186 = 233 × 0,8; sin explicar en los flags) */
            o->hits++; if (getenv("NT_DBG7") && o->action == 800) fprintf(stderr, "H7 hp=%d o=(%.2f,%.2f) seq=%d v=(%.3f,%.3f)\n", d->hp, o->x, o->y, o->pseq, o->ux, o->uy);
            o->cooldown = (o->action == 800 && !getenv("NT_OLDBOX")) ? 0 : (o->action == 800 && getenv("NT_S3")) ? 0 : d->hitstop > 0 ? d->hitstop - 1 : 0;
            d->x = d->step_x0; d->y = d->step_y0; /* el golpe recibido en este paso anula el movimiento del defensor (deck_vs 334) */
            continue;
        }
        int homing = o->action == OBJ_HOMING;
        /* 5C (801, reimu_basico_objs 1340-1366): sale a 10 y acelera 0,35 por paso; tras
           golpear sigue a 2,35 y vuelve a golpear cada 6 pasos, 3 veces como máximo. El
           seguimiento del rival aún no está modelado (en las trazas va a la misma altura). */
        if (o->action == OBJ_SEAL) {
            /* esfera de 214 (skills 274-307): sin moverse al nacer, avanza 14 pasos y se para;
               5 pasos después estalla (secuencia 3, ±35×115) y golpea al estallar y 6 pasos
               más tarde; desaparece a los 34 pasos. Los 4 satélites son decorativos */
            o->age++; /* 1 en el paso en que nace */
            if (o->age == 1) continue;
            if (o->age <= 15) { o->x += o->speed * o->ux; continue; }
            if (o->age > (o->hits ? o->pseq + 13 : 120)) { o->alive = 0; continue; } /* vive 13 pasos tras el primer golpe (skills: 21 → 34; 505largo: 50 → 63) */ /* sin dos golpes sigue esperando al rival (505largo 3207: golpea a los 51 pasos) */
            if (o->age < 21 || (o->hits && o->age - o->since_hit < 6)) continue;
            if (o->hits >= 2 && d->combo_hits == o->ppose) continue; /* dos golpes seguidos como máximo, salvo que otro golpe se cuele entre medias (505largo 3219, skills 306) */ /* golpea en cuanto solapa, con 6 pasos entre golpes (505largo 3207) */
            const T123Move *sm = t123_pattern_move(owner->pat, OBJ_SEAL, 3);
            const T123Pose *dp = target_pose(d, 1); /* la postura del defensor antes de los golpes de este paso (reimu_hechizos 4008) */
            if (!sm || !sm->sequence.count || !dp) continue;
            const T123Pose *p = &sm->poses[0];
            WBox ab = {o->x + p->attack[0].left, o->x + p->attack[0].right, o->y - p->attack[0].down, o->y - p->attack[0].up};
            int hit = 0;
            for (unsigned j = 0; j < dp->hurt_count && !hit; j++) hit = overlap_obj(ab, world_box(d, &dp->hurt[j]));
            if (!hit) continue;
            if (obj_grazed(d, p)) continue; /* graze */
            if (!o->hits) { o->pseq = o->age; } o->hits++; o->since_hit = o->age;
            apply_hit(p, d, owner);
            d->melee_hit = 0; o->ppose = d->combo_hits;
            d->hitstop = defender_updated ? pat_short(p, 8) - 1 : pat_short(p, 8);
            continue;
        }
        if (o->action == OBJ_STAR) {
            /* hechizo 200 (reimu_usocarta 1972-2057): frena 0,6 por paso hasta pararse, un paso
               parado y entonces acelera 1,5 por paso hacia el rival (x, y + 100) sumando ese
               vector a la velocidad; desaparece a los 66 pasos. No golpea al muñeco tumbado
               (las trazas no cubren los golpes) */
            /* tras golpear se queda quieto 22 pasos y desaparece (reimu_hechizos 4008-4030) */
            if (o->ang > 0) { if (++o->ang >= 23) o->alive = 0; continue; }
            ++o->age;
            if (o->age > 66) { o->alive = 0; continue; }
            if (!o->hits) {
                o->speed -= 0.6f;
                if (o->speed < 0.001f) { o->speed = 0; o->hits = 1; o->ang = 0; o->hits = 2; }
                o->x += o->speed * o->ux; o->y += o->speed * o->uy;
                if (o->hits == 2) { o->ux = o->uy = 0; o->hits = 3; } /* a partir de aquí ux/uy son la velocidad */
            } else if (o->hits == 3) {
                o->hits = 4; /* un paso parado */
            } else {
                /* gira como mucho 0,5 grados por paso hacia el rival (x, y + 100) y acelera 1,5
                   (ajustado con reimu_hechizos2 4143-4153: error de 0,1 px; parado, apunta directo) */
                float dx = d->x - o->x, dy = d->y + 100.0f - o->y;
                float want = atan2f(dy, dx), sp = sqrtf(o->ux * o->ux + o->uy * o->uy);
                float ang = sp > 0.0001f ? atan2f(o->uy, o->ux) : want;
                float diff = want - ang;
                while (diff > 3.14159265f) diff -= 6.28318531f;
                while (diff < -3.14159265f) diff += 6.28318531f;
                const float lim = 0.5f * 3.14159265f / 180.0f;
                ang += diff > lim ? lim : diff < -lim ? -lim : diff;
                sp += 1.5f;
                o->ux = sp * cosf(ang); o->uy = sp * sinf(ang);
                o->x += o->ux; o->y += o->uy;
            }
            if (o->x < -400 || o->x > 1700) { o->alive = 0; continue; }
            {
                /* golpea una vez con los datos de la pose 0 de su secuencia (3, 4 o 5): 350 de daño,
                   parón 10 y lanzamiento 71 con vx 4, vy 16 */
                const T123Move *sm = t123_pattern_move(owner->pat, OBJ_STAR, (unsigned)o->cooldown);
                static const T123Pose *st_dp; static int st_step = -1; static const Fighter *st_d;
                if (st_step != owner->step || st_d != d) {
                    st_step = owner->step; st_d = d;
                    st_dp = d->pre_pose; /* la postura del defensor antes de los golpes de este paso (reimu_hechizos 4008) */
                    /* en el último paso del despertar (199, pose 5, sin cajas) el original ya lo golpea como
                       si estuviera en la pose 0 de la acción 3 (reimu_hechizos2 4129); vale para todas las estrellas del paso (press_hechizos2 3974) */
                    if (d->action == 199 && d->anim.pose == 5 && st_dp && !st_dp->hurt_count) {
                        const T123Move *wm = t123_pattern_move(d->pat, 3, 0);
                        if (wm && wm->sequence.count) st_dp = &wm->poses[0];
                    }
                }
                const T123Pose *dp = st_dp;
                if (!sm || !sm->sequence.count || !sm->poses[0].attack_count || !dp) continue;
                const T123Pose *p = &sm->poses[0];
                WBox ab = {o->x + p->attack[0].left, o->x + p->attack[0].right, o->y - p->attack[0].down, o->y - p->attack[0].up};
                int hit = 0;
                for (unsigned j = 0; j < dp->hurt_count && !hit; j++) hit = overlap_obj(ab, world_box(d, &dp->hurt[j]));
                if (getenv("NT_DBG15") && owner->step > 3970 && owner->step < 3980) fprintf(stderr, "star st=%d o=(%.1f,%.1f) seq=%d hit=%d dact=%d dpose=%d nh=%u ab=[%.0f,%.0f,%.0f,%.0f]%c", owner->step, o->x, o->y, o->cooldown, hit, d->action, d->anim.pose, dp->hurt_count, ab.x0, ab.x1, ab.h0, ab.h1, 10);
                if (!hit) continue;
            if (obj_grazed(d, p)) continue; /* graze */
                apply_hit(p, d, owner);
                d->melee_hit = 0;
                d->hitstop = pat_short(p, 8) ? (defender_updated ? pat_short(p, 8) - 1 : pat_short(p, 8)) : 0;
                if (!d->hitstop && !defender_updated) d->just_hit = 1;
                o->ang = 1;
            }
            continue;
        }
        if (o->action == OBJ_FIELD) { if (++o->age > 122) o->alive = 0; continue; }
        if (o->action == 811) {
            /* ráfaga de la 505 (alternas 8039-8071): tres proyectiles; caja -105..50 de la secuencia 0 */
            static int C = -1; if (C < 0) { const char *e = getenv("NT_811C"); C = e ? atoi(e) : 2; }
            ++o->age;
            if (o->age == 1) o->base_speed = o->speed;
            float base = o->base_speed;
            float sp = base;
            if (o->hits) { int j = o->since_hit++ - 1; if (j >= 0) sp = base * (j % 3 == 2 ? 0.5f : 0.1f); }
            o->speed = sp;
            o->x += sp * o->ux; o->y += sp * o->uy;
            if (o->age > 40) { o->alive = 0; continue; }
            if (o->hits >= 6) continue; /* seis golpes por proyectil como máximo (alternas 8046-8062 y 8374-8390) */
            if (o->cooldown > 0) { o->cooldown--; continue; }
            const T123Move *m1 = t123_pattern_move(owner->pat, 811, 0);
            const T123Pose *dp = pred811; /* con la pose que tendrá tras avanzar este paso, fijada antes de los golpes del paso (505corto 4420) */
            if (!m1 || !m1->sequence.count || !dp) continue;
            const T123Pose *p = &m1->poses[0];
            float l8 = p->attack[0].left, r8 = p->attack[0].right;
            if (owner->dir < 0) { float t8 = l8; l8 = -r8; r8 = -t8; }
            WBox ab = {o->x + l8, o->x + r8, o->y - p->attack[0].down, o->y - p->attack[0].up};
            int hit = 0;
            for (unsigned j = 0; j < dp->hurt_count && !hit; j++) hit = overlap_obj(ab, world_box(d, &dp->hurt[j]));
            if (getenv("NT_DBG3") && o->age <= 3) { WBox hb = world_box(d, &dp->hurt[0]); fprintf(stderr, "t811 age=%d ab=%.1f..%.1f/%.1f..%.1f hurt0=%.1f..%.1f/%.1f..%.1f n=%u dy=%.1f dir=%d\n", o->age, ab.x0, ab.x1, ab.h0, ab.h1, hb.x0, hb.x1, hb.h0, hb.h1, dp->hurt_count, d->y, d->dir); }
            if (!hit) continue;
            if (obj_grazed(d, p)) continue; /* graze */
            apply_hit(p, d, owner);
            d->melee_hit = 0;
            if (getenv("NT_DBG")) fprintf(stderr, "h811 age=%d ang=%.0f x=%.1f hp=%d\n", o->age, o->ang, o->x, d->hp);
            d->hitstop = defender_updated ? pat_short(p, 8) - 1 : pat_short(p, 8);
            d->combo_flags |= 1; o->hits++; o->since_hit = o->since_hit ? o->since_hit : 1; o->cooldown = C;
            continue;
        }
        if (o->action == 812) {
            /* proyectil de la 510 (alternas 6392-6420): 15 de velocidad a ±20 grados; desde el paso 12 pierde un 10 % por
               paso; con la secuencia 1 (paso 11) golpea con la caja de ±43 y, al golpear, se queda quieto hasta los 29 pasos */
            if (o->hits) { if (++o->age >= 29) o->alive = 0; continue; }
            ++o->age;
            if (o->age >= 12) o->speed -= 1.5f;
            o->x += o->speed * o->ux; o->y += o->speed * o->uy;
            if (o->age <= 10) continue;
            const T123Move *m8 = t123_pattern_move(owner->pat, 812, 1);
            const T123Pose *dp = d->pre_pose;
            unsigned pi = ((unsigned)(o->age - 10) / 5) % 2;
            if (!m8 || pi >= m8->sequence.count || !dp) continue;
            const T123Pose *p = &m8->poses[pi];
            if (!p->attack_count) continue;
            WBox ab = {o->x + p->attack[0].left, o->x + p->attack[0].right, o->y - p->attack[0].down, o->y - p->attack[0].up};
            int hit = 0;
            for (unsigned j = 0; j < dp->hurt_count && !hit; j++) hit = overlap_obj(ab, world_box(d, &dp->hurt[j]));
            if (!hit) continue;
            if (obj_grazed(d, p)) continue; /* graze */
            apply_hit(p, d, owner);
            d->melee_hit = 0;
            if (!is_launched(d->action)) { set_action(d, ACT_HIT_HEAVY); d->vx = -25.0f; }
            d->hitstop = defender_updated ? pat_short(p, 8) - 1 : pat_short(p, 8);
            o->hits++;
            continue;
        }
        if (o->action == OBJ_SEAL2) {
            /* sellos del 219: órbita elíptica que se abre durante 50 pasos hasta 127 x 25 y sigue girando (aproximación) */
            ++o->age;
            float t = (float)o->age, rr = t < 50.0f ? t / 50.0f : 1.0f;
            float th = (o->ang + 5.04f * t) * 3.14159265f / 180.0f;
            o->x = o->ux + 127.0f * rr * cosf(th); o->y = owner->y + 100.0f + 25.0f * rr * sinf(th);
            if (o->age > 916) o->alive = 0;
            continue;
        }
        if (o->action == OBJ_BARRIER) {
            if (++o->age > 320) o->alive = 0; /* sin golpes por ahora (sin datos de rival cerca) */
            continue;
        }
        if (o->action == OBJ_PILLAR2) {
            /* columna del hechizo 206: se queda sobre Reimu; seq 0 (6 pasos), seq 1 en bucle de 22 poses, seq 2
               al final hasta unos 131 + 30 pasos. Sin golpes por ahora (sin datos) */
            if (++o->age > 160) o->alive = 0;
            continue;
        }
        if (o->action == OBJ_YY) {
            /* esfera del hechizo 209: una pose por paso. Pose 0 a 26 de la secuencia 0 (con caja de
               ataque 120 desde la 15) y 0 a 30 de la 1 (con caja siempre); luego sin caja y desaparece a
               los 70 pasos. Golpea cada 8 pasos, hasta 5 veces (550 de daño, lanza con la reacción 74) */
            int age = o->age++;
            if (age >= 70) { o->alive = 0; continue; }
            if (o->cooldown > 0) o->cooldown--;
            /* la caja acaba cuando Reimu pasa a su secuencia 2 (2889), no a los 57 pasos */
            if (age < 15 || !(owner->action == 609 && owner->anim.sequence < 2) || o->cooldown > 0 || o->hits >= 5) continue;
            unsigned seq = age < 27 ? 0u : 1u, pi = age < 27 ? (unsigned)age : (unsigned)(age - 27);
            const T123Move *om = t123_pattern_move(owner->pat, OBJ_YY, seq);
            const T123Pose *dp = target_pose(d, 1);
            if (!om || om->sequence.count <= pi || !om->poses[pi].attack_count || !dp) continue;
            const T123Pose *p = &om->poses[pi];
            WBox ab = {o->x + p->attack[0].left, o->x + p->attack[0].right, o->y - p->attack[0].down, o->y - p->attack[0].up};
            int hit = 0;
            for (unsigned j = 0; j < dp->hurt_count && !hit; j++) hit = overlap_obj(ab, world_box(d, &dp->hurt[j]));
            if (!hit) continue;
            if (obj_grazed(d, p)) continue; /* graze */
            apply_hit(p, d, owner);
            d->melee_hit = 0;
            d->hitstop = pat_short(p, 8) ? (defender_updated ? pat_short(p, 8) - 1 : pat_short(p, 8)) : 0;
            if (!d->hitstop && !defender_updated) d->just_hit = 1;
            o->hits++;
            o->cooldown = 8;
            continue;
        }
        if (o->action == 805 && owner->ch == 1 && !owner->puppet) {
            /* 5C de Sanae (sanae_basico 1445-1500): la cabeza (seq 0) frena ×0,92 y no golpea; a los 30 pasos sale de ella la
               cabeza rápida (seq 4), que acelera 1,5 por paso y golpea hasta 4 veces con la caja de la seq 0, quedándose
               quieta 3 pasos tras cada golpe */
            o->age++;
            if (o->pseq == 0) {
                if (o->age > 1) { o->speed *= 0.92f; o->x += o->speed * o->ux; } /* el paso en que nace no se mueve (sanae_skills 973) */
                if (getenv("NT_DBG17")) fprintf(stderr, "head st=%d age=%d x=%.2f v=%.3f%c", owner->step, o->age, o->x, o->speed, 10);
                if (o->age == 31) for (int i2 = 0; i2 < MAX_OBJECTS; i2++) if (!owner->objs[i2].alive) {
                    BattleObject *q = &owner->objs[i2];
                    memset(q, 0, sizeof *q);
                    q->alive = 1; q->action = 805; q->pseq = 4; q->x = o->x - o->speed * o->ux; /* desde la posición de antes de moverse (wsk 1003) */ q->y = o->y; q->ux = o->ux;
                    break;
                }
                if (o->age > 120) { o->alive = 0; continue; }
                if (o->hits || o->age >= 31) continue;
                /* la cabeza lenta también golpea una vez si alcanza al rival, antes de soltar la rápida (sanae_skills 989) */
            } else {
            if (o->cooldown > 0) { o->cooldown--; continue; }
            if (o->age > 1) { o->speed += 1.5f; o->x += o->speed * o->ux; }
            if (o->x < -100 || o->x > 1380 || o->age > 150) { o->alive = 0; continue; }
            if (o->hits >= 4 || o->age <= 1) continue;
            }
            const T123Move *pm = t123_pattern_move(owner->pat, 805, 0);
            const T123Pose *dp = getenv("NT_805TP") ? target_pose(d, 0) : obj_target_pose(d);
            if (!pm || !pm->sequence.count || !pm->poses[0].attack_count || !dp) continue;
            const T123Pose *p = &pm->poses[0];
            float l = p->attack[0].left, r = p->attack[0].right, up = p->attack[0].up, dn = p->attack[0].down;
            if (o->ux < 0) { float t = l; l = -r; r = -t; }
            float ox = (getenv("NT_805POST") || o->pseq == 0) ? o->x : o->x - o->speed * o->ux; /* prueba con la posición de antes de moverse (sanae_basico 1481) */
            if (o->pseq == 4 && !getenv("NT_805OLD")) {
                /* cabeza rápida: caja propia (+0x1b0) que crece, ±(33 + edad) × ±(78 + 2·edad), con la posición ya movida (wsk 1007) */
                float hw = 33.0f + (float)o->age, hh = 78.0f + 2.0f * (float)o->age;
                l = -hw; r = hw; up = -hh; dn = hh; ox = o->x;
            }
            WBox ab = {ox + l, ox + r, o->y - dn, o->y - up};
            int hit = 0;
            for (unsigned j = 0; j < dp->hurt_count && !hit; j++) hit = overlap_obj(ab, world_box(d, &dp->hurt[j]));
            if (getenv("NT_DBG17")) { fprintf(stderr, "h805 st=%d seq=%d age=%d o=(%.2f,%.2f) ab=[%.1f,%.1f,%.1f,%.1f] d=(%.1f,%.1f) act=%d hit=%d", owner->step, o->pseq, o->age, o->x, o->y, ab.x0, ab.x1, ab.h0, ab.h1, d->x, d->y, d->action, hit); for (unsigned j = 0; j < dp->hurt_count; j++) { WBox w = world_box(d, &dp->hurt[j]); fprintf(stderr, " [%.0f,%.0f,%.0f,%.0f]", w.x0, w.x1, w.h0, w.h1); } fputc(10, stderr); }
            if (!hit) continue;
            if (obj_grazed(d, p)) continue; /* graze */
            apply_hit(p, d, owner);
            d->combo_flags |= 1;
            d->melee_hit = 0;
            d->hitstop = pat_short(p, 8) ? (defender_updated ? pat_short(p, 8) - 1 : pat_short(p, 8)) : 0;
            if (!d->hitstop && !defender_updated) d->just_hit = 1;
            o->hits++; if (o->pseq) o->cooldown = 3;
            continue;
        }
        if ((o->action == 853 || o->action == 815) && owner->ch == 1 && !owner->puppet) {
            /* 603: el objeto (seq 0, caja ±20) cae con gravedad 0,5; al bajar de 0 explota en (x, −5) con una secuencia al
               azar (5, 6, 7 o 16; sanae_603: 5 ×5, 6 ×3, 7 ×1, 16 ×7); si toca al rival explota en la 7. La explosión
               golpea una vez con las cajas de su pose en sus 10 primeros pasos; dura 6: 30, 16: 38, 5: 83, 7: 87 pasos */
            o->page++;
            const T123Pose *dp = obj_target_pose(d); /* con la seq 2 predicha del lanzado (sanae_603 4192) */
            if (o->pseq == 14) {
                /* cascote: gira 1° por paso hacia (rival.x, rival.y + 100) hasta quedar alineado; golpea una vez y desaparece */
                float tgt = atan2f(d->y + 100.0f - o->y, d->x - o->x) * 57.29577951308232f;
                if (o->cbv) o->cbv = 0;
                else {
                    float df = tgt - o->ang; while (df > 180) df -= 360; while (df <= -180) df += 360;
                    if (fabsf(df) <= 1.0f) o->ang = tgt; else o->ang += df > 0 ? 1.0f : -1.0f;
                }
                o->bvx = 6.0f * cosf(o->ang / 57.29577951308232f); o->bvy = 6.0f * sinf(o->ang / 57.29577951308232f);
                o->x += o->bvx; o->y += o->bvy;
                if (o->y < -250.0f || o->x < -400 || o->x > 1680 || o->page > 240) { o->alive = 0; continue; } /* 240 pasos como mucho (sanae_hechizos 4219-4458) */ /* por debajo de −250 desaparece (sanae_603 4104, 4133) */
            } else if (o->pseq == 0) {
                o->x += o->bvx; o->y += o->bvy; o->bvy -= 0.5f;
                if (o->cooldown == -1) { o->pseq = 7; o->page = 0; o->hits = 0; o->cooldown = 0; }
                if (o->y < 0) {
                    static const int pick[16] = {5,5,5,5,5,6,6,6,7,16,16,16,16,16,16,16};
                    if (o->action == 815) { o->pseq = 7; o->y = -1.5f; } else { o->pseq = pick[game_rand(1, 16)]; o->y = -5.0f; } /* 815 (rana del 520): siempre la 7 (sanae_603 9891) */
                    o->page = 0; o->hits = 0; o->cooldown = 0;
                    if (o->pseq == 6) {
                        /* explosión 6: tres cascotes 14 a 6, separados 120° desde un ángulo al azar (sanae_603 4049) */
                        int th = game_rand(2, 360);
                        for (int k = 0, j = 0; k < 3 && j < MAX_OBJECTS; j++) if (!owner->objs[j].alive) {
                            BattleObject *q = &owner->objs[j];
                            memset(q, 0, sizeof *q);
                            q->alive = 1; q->action = 853; q->pseq = 14; q->x = o->x; q->y = o->y; q->speed = 6.0f;
                            int v = battle_rand_hook ? battle_rand_hook(3, 0) : -1;
                            if (v >= 0) { q->ang = (float)(v - 1000); q->cbv = 1; } /* ángulo ya girado (traza) */
                            else q->ang = (float)(((th + (k == 0 ? 0 : k == 1 ? -120 : 120)) % 360 + 540) % 360 - 180);
                            k++;
                        }
                    }
                }
            }
            if (o->pseq != 0 && o->pseq != 14) {
                int life = o->action == 815 ? 67 : o->pseq == 6 ? 30 : o->pseq == 16 ? 38 : o->pseq == 5 ? 83 : 87;
                if (o->page >= life) { o->alive = 0; continue; }
                if (o->pseq == 6 || (o->pseq == 16 && o->page > 4) || (o->pseq == 5 && o->page > 77) || (o->pseq != 5 && o->page > 10)) continue; /* 16: 4 pasos (sanae_603 6958); 5: hasta la edad 77 (7007, 7014) */
            }
            const T123Move *pm = t123_pattern_move(owner->pat, (unsigned)o->action, (unsigned)o->pseq);
            if (!pm || !pm->sequence.count || !dp) continue;
            const T123Pose *p = &pm->poses[0];
            /* hitsAll (0x100000 de los flags de ataque): también golpea a la dueña, salvo si roza (0x400) o es invulnerable a
               proyectiles (0x4000); cada explosión golpea una vez a cada uno (bits 1 y 2 de hits) (sanae_603 6958) */
            float tx = d->x;
            if (getenv("NT_PRED853") && o->pseq == 0 && !defender_updated && d->hitstop <= 0) { static Fighter tmp; tmp = *d; fighter_update(&tmp); tx = tmp.x; } /* la rana prueba contra el rival ya movido (sanae_hechizos 4230) */
            for (int side = 0; side < 2; side++) {
                Fighter *t = side ? owner : d;
                if (side && !(p->attack_flags & 0x100000)) break;
                if (o->pseq == 5 && (o->hits & (1 << side)) && ++o->cb[side] >= 7) { o->hits &= ~(1 << side); o->cb[side] = 0; } /* la 5 repite cada 7 pasos (sanae_603 6965) */
                if (o->hits & (1 << side)) continue;
                const T123Pose *tp = side ? current_pose(t) : dp;
                if (!tp) continue;
                if (getenv("NT_DBGF") && o->pseq == 0 && !side && o->x > 850 && o->x < 950 && o->y < 140) fprintf(stderr, "frog o=(%.1f,%.1f) tx=%.2f dx=%.2f dir=%d act=%d seq=%d pose=%d hs=%d du=%d%c", o->x, o->y, tx, d->x, d->dir, d->action, d->anim.sequence, d->anim.pose, d->hitstop, defender_updated, 10);
                if (side && (tp->flags & 0x4400)) continue;
                int hit = 0;
                for (unsigned k = 0; k < p->attack_count && !hit; k++) {
                    int lb[4] = {p->attack[k].left, p->attack[k].up, p->attack[k].right, p->attack[k].down}, ob[4];
                    world_ibox(o->x, (o->pseq == 14 && !getenv("NT_DEBCEIL")) ? floorf(o->y) : o->y, owner->dir, lb, ob); /* cascote: y truncada (sanae_hechizos 4281: A = [862, −309, 936, −235] en y 271,2) */
                    for (unsigned j = 0; j < tp->hurt_count && !hit; j++) {
                        const T123Box *hb = &tp->hurt[j];
                        int hl[4] = {hb->left, hb->up, hb->right, hb->down}, hw[4];
                        if (t->spin && !getenv("NT_NOSPIN")) { hit = spun_overlap(t, hb, ob); continue; }
                        world_ibox(side ? t->x : tx, t->y, t->dir, hl, hw);
                        hit = ibox_overlap(ob, hw);
                    }
                }
                if (!hit) continue;
            if (obj_grazed(d, p)) continue; /* graze */
                if (getenv("NT_DBGH8")) fprintf(stderr, "h853 st=%d seq=%d page=%d o=(%.1f,%.1f) side=%d hp=%d%c", owner->step, o->pseq, o->page, o->x, o->y, side, t->hp, 10);
                self_hit = side; apply_hit(p, t, side ? d : owner); self_hit = 0;
                if (side) { t->x = t->step_x0; t->y = t->step_y0; } /* la dueña golpeada no se mueve ese paso (sanae_603 6958) */
                t->melee_hit = 0;
                t->hitstop = pat_short(p, 8) ? (side || defender_updated ? pat_short(p, 8) - 1 : pat_short(p, 8)) : 0;
                if (!t->hitstop && !defender_updated && !side) t->just_hit = 1;
                t->combo_flags |= 1; /* como la bola 805: los golpes siguientes del combo ×0,8 (sanae_603 4192, 6958) */
                o->hits |= 1 << side; o->cb[side] = 0;
                if (o->pseq == 14) { o->alive = 0; break; }
                if (o->pseq == 0) { o->cooldown = -1; o->hits = 1 << side; break; } /* la rana que toca explota en la 7 al paso siguiente, ya movida (sanae_hechizos 4231) */
            }
            continue;
        }
        if (o->action == 826 && owner->ch == 1 && !owner->puppet) {
            /* 826 (565, sanae_alt104 880-990): 8 pasos quieto; seq 1 a 10 durante 6; seq 2 frena 0,75 hasta 1 y golpea al
               empezar cada vuelta de 8 pasos (5 vueltas y una más, 41 pasos); seq 3 quieto 63 pasos y desaparece */
            o->page++;
            if (o->pseq == 0) { if (o->page >= 9) { o->pseq = 1; o->bvx = 10.0f; } continue; }
            if (o->pseq == 1) { o->x += o->bvx * owner->dir; if (o->page >= 15) { o->pseq = 2; o->bvx = 2.5f; o->cooldown = 0; } else continue; }
            else if (o->pseq == 2) {
                if (o->page >= 56) { o->pseq = 3; o->cooldown = 0; continue; }
                o->bvx = o->bvx - 0.75f > 1.0f ? o->bvx - 0.75f : 1.0f; o->x += o->bvx * owner->dir;
            } else { if (++o->cooldown >= 63) o->alive = 0; continue; }
            if ((o->page - 15) % 8 != 0) continue;
            const T123Move *pm = t123_pattern_move(owner->pat, 826, 2);
            const T123Pose *dp = obj_target_pose(d);
            if (!pm || !pm->sequence.count || !dp) continue;
            const T123Pose *p = &pm->poses[0];
            int lb[4] = {p->attack[0].left, p->attack[0].up, p->attack[0].right, p->attack[0].down}, ob[4], hit = 0;
            world_ibox(o->x, o->y, owner->dir, lb, ob);
            for (unsigned j = 0; j < dp->hurt_count && !hit; j++) {
                const T123Box *hb = &dp->hurt[j];
                int hl[4] = {hb->left, hb->up, hb->right, hb->down}, hw[4];
                world_ibox(d->x, d->y, d->dir, hl, hw);
                hit = ibox_overlap(ob, hw);
            }
            if (!hit) continue;
            if (obj_grazed(d, p)) continue; /* graze */
            { int cf = d->combo_flags; apply_hit(p, d, owner); d->combo_flags = cf; } /* sus golpes no marcan el ×0,8 (sanae_alt104 902) */
            d->melee_hit = 0;
            d->hitstop = pat_short(p, 8) ? (defender_updated ? pat_short(p, 8) - 1 : pat_short(p, 8)) : 0;
            if (!d->hitstop && !defender_updated) d->just_hit = 1;
            continue;
        }
        if (o->action == 807 && owner->ch == 1 && !owner->puppet) {
            /* torbellino del 6C (sanae_normales 1058-1120): pose 0 quieto 12 pasos; pose 1 sale a 35 y frena 1,5 por paso,
               golpea una vez con la caja de su pose 1 (tras moverse); con 0,5 pasa a la pose 2 y retrocede acelerando 0,1;
               desaparece a los 62 pasos de nacer */
            o->page++;
            if (o->page > 62) { o->alive = 0; continue; }
            if (o->ppose == 0) { if (o->page >= 13) { o->ppose = 1; o->bvx = 35.0f; } continue; }
            if (o->ppose == 1) {
                if (o->bvx <= 0.5f) { o->ppose = 2; o->bvx = 0; continue; }
                o->bvx -= 1.5f;
            } else o->bvx -= 0.1f;
            o->x += o->bvx * owner->dir;
            if (o->ppose != 1 || o->hits) continue;
            const T123Move *pm = t123_pattern_move(owner->pat, 807, 0);
            const T123Pose *dp = target_pose(d, 0);
            if (!pm || pm->sequence.count < 2 || !dp) continue;
            const T123Pose *p = &pm->poses[1];
            if (!p->attack_count) continue;
            int lb[4] = {p->attack[0].left, p->attack[0].up, p->attack[0].right, p->attack[0].down}, ob[4], hit = 0;
            world_ibox(o->x, o->y, owner->dir, lb, ob);
            for (unsigned j = 0; j < dp->hurt_count && !hit; j++) {
                const T123Box *hb = &dp->hurt[j];
                int hl[4] = {hb->left, hb->up, hb->right, hb->down}, hw[4];
                world_ibox(d->x, d->y, d->dir, hl, hw);
                hit = ibox_overlap(ob, hw);
            }
            if (!hit) continue;
            if (obj_grazed(d, p)) continue; /* graze */
            apply_hit(p, d, owner);
            d->melee_hit = 0;
            d->hitstop = pat_short(p, 8) ? (defender_updated ? pat_short(p, 8) - 1 : pat_short(p, 8)) : 0;
            if (!d->hitstop && !defender_updated) d->just_hit = 1;
            o->hits = 1;
            continue;
        }
        if (o->action == 806 && owner->ch == 1 && !owner->puppet) {
            /* bala del 2C de Sanae (sanae_normales 914-993): recta a 10; golpea una vez con la caja a medida ±(36 + techo(2·edad/3));
               tras golpear se queda quieta mientras dura el parón del rival; a los 6 pasos del golpe, o al pasar por debajo
               de y = −20, se apaga: velocidad ×0,75 por paso durante 24 pasos y desaparece */
            o->page++;
            if (o->speed > 0) { if (++o->speed > 25) { o->alive = 0; continue; } o->bvx *= 0.75f; o->bvy *= 0.75f; o->x += o->bvx; o->y += o->bvy; continue; }
            if (o->hits) {
                o->cooldown++;
                if (o->cooldown >= 6) { o->speed = 1; o->bvx *= 0.75f; o->bvy *= 0.75f; o->x += o->bvx; o->y += o->bvy; continue; }
                if (d->hitstop > 0) continue;
                o->x += o->bvx; o->y += o->bvy;
                continue;
            }
            if (o->y < -20.0f) { o->speed = 1; o->bvx *= 0.75f; o->bvy *= 0.75f; o->x += o->bvx; o->y += o->bvy; continue; }
            o->x += o->bvx; o->y += o->bvy;
            if (d->hitstop > 3) continue; /* con el rival recién golpeado (parón > 3) no golpea: sanae_normales 936 no, 937 sí */
            const T123Move *pm = t123_pattern_move(owner->pat, 806, 4);
            const T123Pose *dp = target_pose(d, 0);
            if (!pm || !pm->sequence.count || !dp) continue;
            const T123Pose *p = &pm->poses[0];
            int hh = 36 + (2 * (o->page - 1) + 2) / 3, lb[4] = {-hh, -hh, hh, hh}, ob[4], hit = 0;
            if (getenv("NT_806A")) hh = 36 + (2 * o->page + 2) / 3, lb[0] = lb[1] = -hh, lb[2] = lb[3] = hh;
            world_ibox(o->x, o->y, owner->dir, lb, ob);
            for (unsigned j = 0; j < dp->hurt_count && !hit; j++) {
                const T123Box *hb = &dp->hurt[j];
                int hl[4] = {hb->left, hb->up, hb->right, hb->down}, hw[4];
                world_ibox(d->x, d->y, d->dir, hl, hw);
                hit = ibox_overlap(ob, hw);
            }
            if (!hit) continue;
            if (obj_grazed(d, p)) continue; /* graze */
            apply_hit(p, d, owner);
            d->melee_hit = 0;
            d->hitstop = pat_short(p, 8) ? (defender_updated ? pat_short(p, 8) - 1 : pat_short(p, 8)) : 0;
            if (!d->hitstop && !defender_updated) d->just_hit = 1;
            o->hits = 1;
            continue;
        }
        if (o->action == 800 && owner->ch == 1 && !owner->puppet) {
            /* bala del 5B de Sanae: quieta hasta el lanzamiento, luego en línea recta; un golpe y se para (sanae_basico) */
            if (o->hits) { if (++o->age > 6) o->alive = 0; continue; }
            if (o->speed == 0) continue;
            o->x += o->bvx; o->y += o->bvy;
            if (o->x < -100 || o->x > 1380) { o->alive = 0; continue; }
            const T123Move *pm = t123_pattern_move(owner->pat, 800, 0);
            const T123Pose *dp = getenv("NT_X1") ? obj_target_pose(d) : getenv("NT_X2") ? current_pose(d) : target_pose(d, 0);
            if (!pm || !pm->sequence.count || !pm->poses[0].attack_count || !dp) continue;
            const T123Pose *p = &pm->poses[0];
            /* el original prueba la bala contra el rival ya movido en este paso y, si golpea, deshace ese movimiento
               (sanae_normales 603: segunda bala del 2B con el muñeco saliendo del parón) */
            float tx = d->x;
            if (!defender_updated && d->hitstop <= 0 && !getenv("NT_NOPRED")) { static Fighter tmp; tmp = *d; fighter_update(&tmp); tx = tmp.x; }
            int a = (int)(-atan2f(o->bvy, o->bvx * owner->dir) * 57.29577951308232f), lb[4], ob[4], rv[4], hit = 0;
            rot_box(p->attack[0].left, p->attack[0].up, p->attack[0].right, p->attack[0].down, a, 0, 0, lb);
            world_ibox(o->x, o->y, owner->dir, lb, ob);
            rot_vec_geo(p->attack[0].left, p->attack[0].up, p->attack[0].right, p->attack[0].down, a, ob, rv);
            for (unsigned j = 0; j < dp->hurt_count && !hit; j++) {
                const T123Box *hb = &dp->hurt[j];
                int hl[4] = {hb->left, hb->up, hb->right, hb->down}, hwb[4];
                world_ibox(tx, d->y, d->dir, hl, hwb);
                hit = rot_hit(ob, rv, hwb);
            }
            if (!hit) continue;
            if (obj_grazed(d, p)) continue; /* graze */
            if (getenv("NT_DBGB")) fprintf(stderr, "hit800 o=(%.2f,%.2f) d=(%.2f) a=%d ob=%d,%d,%d,%d%c", o->x, o->y, d->x, a, ob[0],ob[1],ob[2],ob[3],10);
            apply_hit(p, d, owner);
            d->melee_hit = 0;
            d->hitstop = pat_short(p, 8) ? (defender_updated ? pat_short(p, 8) - 1 : pat_short(p, 8)) : 0;
            if (!d->hitstop && !defender_updated) d->just_hit = 1;
            o->hits = 1; o->bvx = o->bvy = 0;
            continue;
        }
        if (o->action == 821) {
            o->age++;
            if (o->pseq == 0) {
                o->x += o->bvx; o->y += o->bvy;
                if (o->y < 0) { o->pseq = 1; o->bvx *= 0.25f; o->bvy = 12.5f; continue; } /* al tocar el suelo rebota sin golpe (5811-5815) */
            } else {
                o->bvy -= 0.25f; o->x += o->bvx; o->y += o->bvy;
                if (o->y < -50 || o->age > 200) o->alive = 0;
                continue;
            }
            if (o->hits || o->x < -200 || o->x > 1480) { if (o->x < -200 || o->x > 1480) o->alive = 0; continue; }
            const T123Move *pm = t123_pattern_move(owner->pat, 821, 0);
            if (!pm || !pm->sequence.count || !pm->poses[0].attack_count) continue;
            const T123Pose *p = &pm->poses[0];
            const T123Pose *dp = target_pose(d, 0);
            if (!dp) continue;
            int a = (int)o->ang, lb[4], ob[4], rv[4], hit = 0;
            rot_box(p->attack[0].left, p->attack[0].up, p->attack[0].right, p->attack[0].down, a, 0, 0, lb);
            world_ibox(o->x, o->y, owner->dir, lb, ob);
            rot_vec_geo(p->attack[0].left, p->attack[0].up, p->attack[0].right, p->attack[0].down, a, ob, rv);
            for (unsigned j = 0; j < dp->hurt_count && !hit; j++) {
                const T123Box *hb = &dp->hurt[j];
                int hl[4] = {hb->left, hb->up, hb->right, hb->down}, hwb[4];
                world_ibox(d->x, d->y, d->dir, hl, hwb);
                hit = rot_hit(ob, rv, hwb);
            }
            if (getenv("NT_DBG14")) fprintf(stderr, "p821 st=%d o=(%.2f,%.2f) a=%d ob=[%d,%d,%d,%d] hit=%d%c", owner->step, o->x, o->y, a, ob[0], ob[1], ob[2], ob[3], hit, 10);
            if (!hit) continue;
            if (obj_grazed(d, p)) continue; /* graze */
            hit_boost = o->boost;
            apply_hit(p, d, owner);
            d->melee_hit = 0;
            d->hitstop = pat_short(p, 8) ? (defender_updated ? pat_short(p, 8) - 1 : pat_short(p, 8)) : 0;
            if (!d->hitstop && !defender_updated) d->just_hit = 1;
            o->hits = 1;
            continue;
        }
        if (o->action == 857) {
            o->age++;
            if (o->age > 105) { o->alive = 0; continue; }
            if (o->age <= 15) {
                o->bvx *= 0.85f; o->bvy *= 0.85f;
                if (o->age == 15) { float v = sqrtf(o->bvx * o->bvx + o->bvy * o->bvy); if (v > 2.0f) { o->bvx = o->bvx * 2.0f / v; o->bvy = o->bvy * 2.0f / v; } } /* después, velocidad fija de 2 como mucho (b607mid) */
            }
            o->x += o->bvx; o->y += o->bvy;
            int hw = 2 * (o->age - 13); if (hw > 20) hw = 20;
            float dx = o->x - o->bx, dy = o->y - o->by;
            int lim = getenv("NT_RAYLIM") ? atoi(getenv("NT_RAYLIM")) : 79;
            if (o->age <= lim) o->speed = sqrtf(dx * dx + dy * dy); /* desde cierta edad el largo deja de crecer y el rayo ya no golpea (w607e 3290: 1354) */
            int len = (int)(o->speed * 1.41421356f); /* cuerda hasta el padre vecino: r·√2 */
            if (getenv("NT_DBG10") && owner->step == 3291) fprintf(stderr, "lenx o=(%.2f,%.2f) age=%d len=%d%c", o->x, o->y, o->age, len, 10);
            if (o->age > lim) continue;
            const T123Move *rm = t123_pattern_move(owner->pat, 857, 3);
            static const T123Pose *ray_dp; static int ray_step = -1; static const Fighter *ray_d;
            static int ray_hs0;
            if (ray_step != owner->step || ray_d != d) {
                ray_step = owner->step; ray_d = d; ray_hs0 = d->hitstop;
                /* con el defensor en parón, sus cajas no se recalculan: siguen las de antes del golpe (n607 3203-3212 sin golpes; 3268 sí) */
                /* cajas del defensor recalculadas con su pose actual, aunque esté en parón (w607d 3268: 71 seq 0), una vez por paso antes del primer golpe */
                if (getenv("NT_RAYKEEP") && ray_hs0 > 0 && d->keep_pose) ray_dp = (const T123Pose *)d->keep_pose;
                else { const T123Pose *sv = d->pre_pose; d->pre_pose = current_pose(d); ray_dp = target_pose(d, 0); d->pre_pose = sv; d->keep_pose = ray_dp; }
                /* el rival aún no se ha actualizado en este paso: si el lanzado (71/72/74) va a pasar de la seq 1 a la 2 (vy < 2), la prueba ya usa la seq 2 (hechizos6 7532) */
                if (!getenv("NT_NOPRED2") && d->hitstop <= 0 && (d->action == 71 || d->action == 72 || d->action == ACT_LAUNCHED) && d->anim.sequence == 1 && d->vy < 1.999f) {
                    const T123Move *lm = t123_pattern_move(d->pat, d->action, 2);
                    if (lm && lm->sequence.count) ray_dp = &lm->poses[0];
                }
            }
            const T123Pose *dp = ray_dp; /* cajas del defensor de antes de los golpes del paso: 4 rayos golpean a la vez (n607 3202) */
            if (!rm || !rm->sequence.count || !dp) continue;
            const T123Pose *p = &rm->poses[0];
            int a = (int)o->ang, lb[4], ob[4], rv[4], hit = 0;
            rot_box(0, -hw, len, hw, a, 0, 0, lb);
            world_ibox(o->x, o->y, owner->dir, lb, ob);
            if (getenv("NT_OLDRV")) rot_vec(0, -hw, len, hw, a, rv); else rot_vec_geo(0, -hw, len, hw, a, ob, rv);
            for (unsigned j = 0; j < dp->hurt_count && !hit; j++) {
                const T123Box *hb = &dp->hurt[j];
                int hl[4] = {hb->left, hb->up, hb->right, hb->down}, hwb[4];
                if (getenv("NT_RAYPOS0")) world_ibox(d->step_x0, d->step_y0, d->dir, hl, hwb); else
                world_ibox(d->x, d->y, d->dir, hl, hwb);
                hit = rot_hit(ob, rv, hwb);
                if (getenv("NT_DBG8") && (owner->step == 3291)) fprintf(stderr, "  rv=[%d,%d,%d,%d] B=[%d,%d,%d,%d] h=%d%c", rv[0], rv[1], rv[2], rv[3], hwb[0], hwb[1], hwb[2], hwb[3], hit, 10);
            }
            if (getenv("NT_DBG8")) fprintf(stderr, "ray st=%d dseq=%d dact=%d hs=%d nh=%u age=%d o=(%.2f,%.2f) a=%d len=%d hw=%d ob=[%d,%d,%d,%d] hit=%d%c", owner->step, d->anim.sequence, d->action, d->hitstop, dp->hurt_count, o->age, o->x, o->y, a, len, hw, ob[0], ob[1], ob[2], ob[3], hit, 10);
            if (!hit) continue;
            if (obj_grazed(d, p)) continue; /* graze */
            hit_boost = o->boost;
            apply_hit(p, d, owner);
            d->melee_hit = 0;
            d->hitstop = pat_short(p, 8) ? (defender_updated ? pat_short(p, 8) - 1 : pat_short(p, 8)) : 0;
            if (!d->hitstop && !defender_updated) d->just_hit = 1;
            o->hits = 1;
            if (getenv("NT_RAYRESET")) { d->x = d->step_x0; d->y = d->step_y0; }
            continue;
        }
        if (o->action == OBJ_ORB2) {
            /* orbe del hechizo 201: frena 0,5 por paso desde 15 hasta 2,5 (25 pasos), luego acelera 0,75 por
               paso hasta 14,5, siempre en línea recta. Pose 0 los primeros 25 pasos (caja 32, 450 de daño) y
               pose 1 después (caja 64, 800); al golpear pasa a la pose 2 (quieto y sin caja) 21 pasos y
               desaparece (reimu_hechizos2 7420-7482) */
            if (o->since_hit == 2) { if (++o->hits > 21) o->alive = 0; continue; }
            ++o->age;
            if (o->age > 1) {
                /* gira hacia el rival (x, y + 100) a un ritmo limitado, desde el segundo paso
                   (ajustado con reimu_hechizos2: tipos 1 y 2 a 34 y 70 grados dan 1 px de error en 36 pasos) */
                float sgn = (float)owner->dir; /* el rumbo está en el marco local del que lanza */
                float dx = (d->x - o->x) * sgn, dy = d->y + 100.0f - o->y;
                float want = atan2f(dy, dx), diff = want - o->ang * 3.14159265f / 180.0f;
                while (diff > 3.14159265f) diff -= 6.28318531f;
                while (diff < -3.14159265f) diff += 6.28318531f;
                /* 2 grados por paso en la pose 0 (hasta la edad 25) y 4,5 desde la pose 1 (hechizos2 7455: 22 → 17,5 → 13) */
                const float lim = (o->age <= 25 ? 2.0f : 4.5f) * 3.14159265f / 180.0f;
                float ang = o->ang * 3.14159265f / 180.0f + (diff > lim ? lim : diff < -lim ? -lim : diff);
                o->ang = ang * 180.0f / 3.14159265f;
                o->ux = cosf(ang) * sgn; o->uy = sinf(ang);
            }
            o->speed = o->age <= 25 ? 15.0f - 0.5f * (float)o->age : o->speed + 0.75f;
            o->x += o->speed * o->ux; o->y += o->speed * o->uy;
            if (o->x < -400 || o->x > 1700 || o->age > 300) { o->alive = 0; continue; }
            const T123Move *om = t123_pattern_move(owner->pat, OBJ_ORB2, 0);
            /* el rival comprueba con la postura que tendrá tras avanzar su animación en este paso si no está
               en parón (reimu_hechizos2 7488: su secuencia 0 de la 71, más ancha, ya no vale) */
            const T123Pose *dp = d->pre_pose;
            if (d->hitstop <= 0 && d->seq_count && !d->timestop) {
                T123Animation tmp = d->anim;
                t123_animation_tick(&tmp, d->seqs, (uint16_t)d->seq_count);
                const T123Move *dm = t123_pattern_move(d->pat, d->action, tmp.sequence);
                if (dm && tmp.pose < dm->sequence.count) dp = &dm->poses[tmp.pose];
            }
            unsigned pi = o->age <= 25 ? 0u : 1u;
            if (!om || om->sequence.count <= pi || !om->poses[pi].attack_count || !dp) continue;
            const T123Pose *p = &om->poses[pi];
            WBox ab = {o->x + p->attack[0].left, o->x + p->attack[0].right, o->y - p->attack[0].down, o->y - p->attack[0].up};
            int hit = 0;
            for (unsigned j = 0; j < dp->hurt_count && !hit; j++) hit = overlap_obj(ab, world_box(d, &dp->hurt[j]));
            if (!hit) continue;
            if (obj_grazed(d, p)) continue; /* graze */
            apply_hit(p, d, owner);
            d->melee_hit = 0;
            d->hitstop = pat_short(p, 8) ? (defender_updated ? pat_short(p, 8) - 1 : pat_short(p, 8)) : 0;
            if (!d->hitstop && !defender_updated) d->just_hit = 1;
            o->since_hit = 2; o->hits = 0; /* pose 2: quieto 21 pasos */
            continue;
        }
        if (o->action == OBJ_ORB) {
            if (o->ang > 0) { if (++o->ang > 5) o->alive = 0; continue; } /* parada en el vértice: 5 pasos */
            /* esfera del hechizo 208: gravedad 0,5 antes de moverse (también al nacer) y un
               golpe con los datos de su pose 0 (reimu_usocarta 1845-1905) */
            o->age++;
            o->uy -= 0.5f;
            /* bajo el suelo rebota (1915: -20,73 → 14,51) y puede volver a golpear */
            if (o->y < 0 && !getenv("NT_OLDORB3") && (o->hits >= 2 || o->page >= 2)) { o->y = o->y; o->ang = 1; continue; } /* gastada (2 golpes o 2 rebotes): se para al tocar el suelo (n607 4614) */
            if (o->y < 0) { o->uy = -o->uy * 0.7f; o->since_hit = 0; o->cooldown = 1; o->bseq = o->age; o->page++; }
            if (!getenv("NT_NOORBWALL") && (o->x > 1260.0f || o->x < 20.0f) && o->ux * (o->x > 640.0f ? 1.0f : -1.0f) > 0) { o->ux = -o->ux; o->since_hit = 0; } /* rebota en la pared y puede volver a golpear (n607 4592-4593) */
            o->x += o->ux;
            o->y += o->uy;
            /* tras rebotar, al llegar al vértice (vy < 0,5) se queda quieta 5 pasos y desaparece
               (reimu_usocarta 2034-2039) */
            if (o->cooldown && o->uy < 0.5f && (o->hits >= 2 || o->page >= 2 || getenv("NT_OLDORB") || (o->hits == 1 && o->bpose - o->bseq <= 1))) { o->ang = 1; continue; } /* solo se para en el vértice tras dos golpes (n607 4585 sigue con uno) */
            if (o->y < -300 || o->age > 300) { o->alive = 0; continue; }
            /* un golpe entre rebotes y dos como máximo; después pasa a la pose 1, sin caja
               (la esfera 2 golpea en 1905 y tras rebotar en 1919; la 1 en 1915) */
            if (getenv("NT_DBG11") && owner->step > 4600 && owner->step < 4610) fprintf(stderr, "orbp st=%d o=(%.2f,%.2f) v=(%.2f,%.2f) sh=%d h=%d%c", owner->step, o->x, o->y, o->ux, o->uy, o->since_hit, o->hits, 10);
            if (getenv("NT_ORB14")) { if (o->since_hit) { if (++o->since_hit <= 14) continue; } } /* vuelve a golpear 14 pasos después (n607 4580, 4593, 4607; usocarta 1905, 1919) */
            else if (o->since_hit || o->hits >= 2) continue;
            const T123Move *om = t123_pattern_move(owner->pat, OBJ_ORB, 0);
            const T123Pose *dp = d->pre_pose; /* la postura del defensor antes de los golpes de este paso (reimu_hechizos 4008) */
            if (!om || !om->sequence.count || !om->poses[0].attack_count || !dp) continue;
            const T123Pose *p = &om->poses[0];
            WBox ab = {o->x + p->attack[0].left, o->x + p->attack[0].right, o->y - p->attack[0].down, o->y - p->attack[0].up};
            int hit = 0;
            for (unsigned j = 0; j < dp->hurt_count && !hit; j++) hit = overlap_obj(ab, world_box(d, &dp->hurt[j]));
            if (getenv("NT_DBG11") && o->x > 1200) { fprintf(stderr, "orb st=%d o=(%.2f,%.2f) ab=[%.1f,%.1f,%.1f,%.1f] d=(%.1f,%.1f) hit=%d", owner->step, o->x, o->y, ab.x0, ab.x1, ab.h0, ab.h1, d->x, d->y, hit); for (unsigned j = 0; j < dp->hurt_count; j++) { WBox w = world_box(d, &dp->hurt[j]); fprintf(stderr, " [%.1f,%.1f,%.1f,%.1f]", w.x0, w.x1, w.h0, w.h1); } fputc(10, stderr); }
            if (!hit) continue;
            if (obj_grazed(d, p)) continue; /* graze */
            apply_hit(p, d, owner);
            d->melee_hit = 0;
            d->hitstop = pat_short(p, 8) ? (defender_updated ? pat_short(p, 8) - 1 : pat_short(p, 8)) : 0;
            if (!d->hitstop && !defender_updated) d->just_hit = 1;
            o->hits++;
            o->since_hit = 1;
            o->bpose = o->age;
            continue;
        }
        if (o->action == OBJ_AMULET2) {
            /* amuletos de 236 (810, reimu_236 583-600 y 811-860), por edad en pasos:
               1-10  secuencia 0: 15 px/paso en línea recta, sin golpear;
               11-34 secuencia 1: frena 1,5 por paso hasta 0;
               35-   secuencia 2: persigue al rival (altura + 100) girando 2 grados por paso y
                     acelerando 0,75 por paso.
               En las secuencias 1 y 2 las poses alternan cada 5 pasos. Golpea con los datos de
               la pose actual (bit 0 de los flags de ataque: reacción 58; sin él, 52). Tras el
               1.er golpe da un paso más y sigue a 0,5 (secuencia 1) o 2,75 (secuencia 2);
               golpea otra vez 6 pasos después y se queda quieto (secuencia 3) */
            ++o->age;
            if (o->hits >= 2) { if (o->age > 120) o->alive = 0; continue; }
            int seq = o->age <= 10 ? 0 : (o->hits == 0 && o->age >= 35) || o->cooldown == 2 ? 2 : 1;
            if (seq == 2 && o->hits == 0) o->cooldown = 2; /* recuerda que ya persigue */
            if (o->hits == 1) {
                o->since_hit++;
                /* secuencia 2: un paso normal, 6 pasos a 2,75 y vuelve a acelerar (236 852-860) */
                if (seq == 1) o->speed = o->since_hit > 1 ? 0.5f : o->speed - 1.5f;
                else if (o->since_hit == 1 || o->since_hit >= 8) o->speed += 0.75f;
                else o->speed = 2.75f;
            } else if (seq == 1) {
                o->speed = o->speed > 1.5f ? o->speed - 1.5f : 0;
            } else if (seq == 2 && o->age > 35) {
                o->speed += 0.75f;
            }
            if (seq == 2 && o->age > 35) {
                float sx = o->ux < 0 ? -1.0f : 1.0f;
                float dx = (d->x - o->x) * sx, dy = d->y + 100.0f - o->y;
                float want = atan2f(dy, dx) * 180.0f / 3.14159265358979f, diff = want - o->ang;
                o->ang += diff > 2.0f ? 2.0f : diff < -2.0f ? -2.0f : diff;
                float rr = o->ang * 3.14159265358979f / 180.0f;
                o->ux = cosf(rr) * sx;
                o->uy = sinf(rr);
            }
            o->x += o->speed * o->ux; o->y += o->speed * o->uy;
            if (o->age > 200 || o->x < -100 || o->x > 1380) { o->alive = 0; continue; }
            if (seq == 0 || (o->hits == 1 && o->since_hit < 6)) continue;
            int pose = ((o->age - (seq == 2 ? 35 : 10)) / 5) % 2;
            const T123Move *am = t123_pattern_move(owner->pat, OBJ_AMULET2, (unsigned)seq);
            const T123Pose *dp = d->pre_pose; /* la postura del defensor antes de los golpes de este paso (reimu_hechizos 4008) */
            if (!am || (unsigned)pose >= am->sequence.count || !dp) continue;
            const T123Pose *p = &am->poses[pose];
            if (!p->attack_count) continue;
            WBox ab = {o->x + p->attack[0].left, o->x + p->attack[0].right, o->y - p->attack[0].down, o->y - p->attack[0].up};
            int hit = 0;
            for (unsigned j = 0; j < dp->hurt_count && !hit; j++) hit = overlap_obj(ab, world_box(d, &dp->hurt[j]));
            if (!hit) continue;
            if (obj_grazed(d, p)) continue; /* graze */
            apply_hit(p, d, owner);
            d->melee_hit = 0;
            if (!(p->attack_flags & 1) && !is_launched(d->action)) { set_action(d, ACT_HIT_HEAVY); d->vx = -25.0f; }
            d->hitstop = defender_updated ? pat_short(p, 8) - 1 : pat_short(p, 8);
            o->hits++;
            o->since_hit = 0;
            continue;
        }
        int wave = o->action == OBJ_WAVE, pillar = o->action == OBJ_PILLAR;
        if (homing) {
            if (o->hits && o->since_hit >= 1) o->speed = 2.35f; else o->speed += 0.35f;
            o->since_hit++;
            if (!o->hits) {
                /* gira 0,5 grados por paso hacia el rival (altura + 100; normales 1234, 2039) */
                float dx = (d->x - o->x) * (o->ux < 0 ? -1.0f : 1.0f), dy = d->y + 100.0f - o->y;
                float want = atan2f(dy, dx) * 180.0f / 3.14159265358979f, diff = want - o->ang;
                o->ang += diff > 0.5f ? 0.5f : diff < -0.5f ? -0.5f : diff;
                float rr = o->ang * 3.14159265358979f / 180.0f, sx = o->ux < 0 ? -1.0f : 1.0f;
                o->ux = cosf(rr) * sx;
                o->uy = sinf(rr);
            }
        }
        else if (!wave && !pillar) o->speed += 0.2f;
        if (wave && o->age >= 10 && !o->hits) o->speed = 1.5f; /* sin golpear, a los 10 pasos pasa a 1,5 (hechizos 3189) */
        if (!wave || o->age > 0) {
            o->x += o->speed * o->ux;
            o->y += o->speed * o->uy;
        }
        if (pillar) { if (++o->age > 27) { o->alive = 0; continue; } if (o->hits) continue; }
        else if (!wave && (++o->age >= 120 || o->x < -100 || o->x > 1380)) { o->alive = 0; continue; }
        if (wave && o->age++ >= 26) { o->alive = 0; continue; }
        if (o->cooldown > 0 && --o->cooldown > 0) continue;
        if (wave && o->hits) { ++o->age; continue; } /* ya golpeó: sigue a 1,5 sin golpear */
        const T123Move *m = t123_pattern_move(owner->pat, o->action, homing ? 1 : 0);
        if (!m || !m->sequence.count || !m->poses[0].attack_count) continue;
        const T123Pose *p = &m->poses[0];
        const T123Pose *dp = target_pose(d, 0); /* la postura del defensor antes de los golpes de este paso (reimu_hechizos 4008) */
        if (!dp) continue; /* también durante el parón del defensor (1240) */
        WBox ab = {o->x + p->attack[0].left, o->x + p->attack[0].right, o->y - p->attack[0].down, o->y - p->attack[0].up};
        int hit = 0;
        for (unsigned j = 0; j < dp->hurt_count && !hit; j++) hit = overlap_obj(ab, world_box(d, &dp->hurt[j]));
        if (wave && (d->action == 0 || d->action == 3 || d->action == 199) && (d->x >= 1239.0f || d->x <= 41.0f) && o->age >= 10) hit = 0; /* solo exploración: pasar de alternas 3566 */
        if (getenv("NT_DBG12") && hit) fprintf(stderr, "gh st=%d act=%d o=(%.2f,%.2f) age=%d d=%d (%.1f)\n", owner->step, o->action, o->x, o->y, o->age, d->action, d->x);
        if (!hit) continue;
            if (obj_grazed(d, p)) continue; /* graze */
        apply_hit(p, d, owner);
            d->melee_hit = 0;
        d->hitstop = pat_short(p, 8) ? (defender_updated ? pat_short(p, 8) - 1 : pat_short(p, 8)) : 0;
        if (!d->hitstop && !defender_updated) d->just_hit = 1; /* normales 753 */
        if (wave) { d->combo_flags |= 2; o->hits = 1; o->speed = 1.5f; continue; }
        if (pillar) { o->hits = 1; continue; }
        if (homing && ++o->hits < 3) { o->since_hit = 0; o->cooldown = 6; } /* frena un paso después (1356) */
        else o->alive = 0;
    }
}


/* pose de la secuencia 0 en la que se gastan las cartas y empieza el parón de 40 pasos: la pose más larga (L) y las
   anteriores que hagan falta hasta sumar 40 pasos (600 y 601: poses 2 a 5; 609 y 610: 0 a 4; 614: la 1; 619: la 3;
   604, 606 y 608: la de 40). En el 604 y el 606 se gasta un paso después de empezar esa pose, sin motivo conocido */
static int spend_pose(const Fighter *f) {
    const T123Move *m = t123_pattern_move(f->pat, f->action, 0);
    if (!m) return 0;
    int L = 0;
    for (unsigned i = 0; i < m->sequence.count; i++) if (m->poses[i].duration > m->poses[L].duration) L = (int)i;
    int sum = m->poses[L].duration, S = L;
    while (sum < 40 && S > 0) { S--; sum += m->poses[S].duration; }
    return S;
}

/* pasos que quedan de poses seguidas con los flags de invulnerabilidad (0x7000), desde la actual */
__attribute__((unused)) static int flagged_left(const Fighter *f) {
    const T123Move *m = t123_pattern_move(f->pat, f->action, f->anim.sequence);
    int n = 0;
    for (unsigned i = f->anim.pose; m && i < m->sequence.count && (m->poses[i].flags & 0x7000); i++) n += m->poses[i].duration;
    return n;
}

void battle_step(Fighter *p1, Fighter *p2, uint16_t in1, uint16_t in2) {
    fesetround(FE_UPWARD); /* el x87 del original redondea hacia +infinito (docs/X87_MODE.md; 505largo 4212: vy 12,5-0,8 = 11,7001) */
    update_keys(p1, in1);
    update_keys(p2, in2);
    p1->hp_start = p1->hp;
    p2->hp_start = p2->hp;
    p1->stop_fresh = p2->stop_fresh = 0;
    p1->step++;
    p2->step++;
    int p2_a0 = p2->action;
    int touching = bodies_touch(p1, p2);
    int at_wall0[2] = {p1->x <= 40.0f || p1->x >= 1240.0f, p2->x <= 40.0f || p2->x >= 1240.0f};
    if (getenv("NT_DBG16") && p1->step >= 1135 && p1->step <= 1143) fprintf(stderr, "hs st=%d p1 hs=%d x=%.2f vx=%.2f act=%d | p2 hs=%d x=%.2f vx=%.2f act=%d%c", p1->step, p1->hitstop, p1->x, p1->vx, p1->action, p2->hitstop, p2->x, p2->vx, p2->action, 10);
    /* empuje en dos pasadas: si ya estaban en contacto, se separan antes de moverse y otra
       vez después (normales 501: el muñeco cae sobre Reimu y se separan 9,25 cada uno) */
    if (touching) resolve_push(p1, p2);
    p1->opponent_x = p2->x; p1->opponent_action = p2->action;
    p2->opponent_x = p1->x; p2->opponent_action = p1->action;
    p1->opponent_y = p2->y;
    p2->opponent_y = p1->y;
    Fighter *both[2] = {p1, p2};
    int star_run[2] = {0, 0};
    for (int i = 0; i < 2; i++) {
        Fighter *f = both[i];
        /* la cadena se registra aunque A llegue durante el parón (reimu_cerca, paso 389) */
        if (f->hit_landed && f->keys[2] == 1 && is_ground_attack(f->action)) f->chain_buffered = 1;
        float x0 = f->x, y0 = f->y;
        f->step_x0 = x0; f->step_y0 = y0;
        /* parón de tiempo del hechizo: 40 pasos desde que se gastan las cartas; el rival no se
           actualiza ni corre su parón por impacto, y los objetos del que declara se paran
           desde el paso siguiente (608: 1791-1830; 600: 1923-1962, el muñeco sale en 1969
           con los 10 pasos de impacto repartidos antes y después) */
        if (both[1 - i]->timestop > 0) {
            int late = both[1 - i]->stop_fresh && f->hitstop <= 0 && (f->action != 98 && f->action != 199) && (f->action != 0 || f->anim.pose_frame + 1 >= f->anim.duration); /* en el aire (hechizos5 3202) también se actualiza ese paso */
            if (!late) continue;
            both[1 - i]->timestop++; /* sigue 40 pasos congelado contando desde el siguiente */
        } /* un rival quieto que justo cambia de pose en el paso en que empieza el parón aún lo hace (hechizos2 7369); en los demás casos se congela al instante (hechizos 3904, usocarta 1923) */
        if (f->timestop > 0) f->timestop--;
        int stop_set = 0;
        int updated = f->hitstop <= 0;
        if (f->gauge_lock > 0) f->gauge_lock--;
        if (f->regen_t > 0) {
            f->regen_t--;
            if (f->spirit < 1000 && !(f->action == 694 && f->anim.sequence == 0)) f->spirit += 10;
        }
        if (f->puppet) {
            /* el estado viene de la traza: se aplica donde el original actualiza al personaje */
            if (f->pend.valid) {
                const Fighter *opp = both[1 - i];
                battle_puppet_state(f, f->pend.x, f->pend.y, f->pend.vx, f->pend.vy, f->pend.action, f->pend.seq, f->pend.pose, f->pend.hp, opp);
                battle_puppet_objects(f, f->pend.obj, f->pend.nobj);
                f->pend.valid = 0;
            }
        }
        else if (f->hitstop > 0) f->hitstop--; /* congelado: ni anima ni se mueve */
        else {
            int sp0 = f->spirit;
            fighter_update(f);
            if (f->ch == 1 && (f->action == 540 || f->action == 545 || f->action == 550)) f->kanako = 210; else
            if (f->kanako > 0 && f->action != 415) f->kanako--; /* baja 1 por paso cuando ya no está la 415 */
            if (f->practice && f->prac_wait > 0 && --f->prac_wait == 0) f->prac_regen = 1;
            if (f->practice && f->prac_regen) { if (f->spirit < 1000) f->spirit += 6; if (f->spirit >= 1000) { f->spirit = 1000; f->prac_regen = 0; } }
            if (!f->practice && !getenv("NT_NOREGEN")) {
                /* recuperación común (f_00463aa0 vía f_0046a330): el gasto (f_0047a9e0) pone la espera +0x4a2 a 45 como mínimo;
                   con espera, baja 1 por paso; sin ella, +6 por paso (+12 con clima 4) hasta el tope (deck_vs 1300-1345) */
                if (f->spirit < sp0 && f->spirit_wait < 45) f->spirit_wait = 45;
                int sp1 = f->spirit; f->regen_undo = 0;
                if (f->spirit_wait > 0) { f->spirit_wait--; f->regen_undo = -1; }
                else if (f->spirit < 1000) { f->spirit += f->weather == 4 ? 12 : 6; if (f->spirit > 1000) f->spirit = 1000; f->regen_undo = f->spirit - sp1; }
            }
            if (f->action >= 600 && f->action < 690) {
                /* el espíritu del que lanza el hechizo sube 6 por paso a partir de unos pasos desde la carta (medido: 600 a los
                   80, 601 a los 70, 606 a los 85, 610 a los 80, 614 a los 82; hechizos3, hechizos2, hechizos4 y hechizos5) */
                int start = f->action == 600 ? 80 : f->action == 601 ? 70 : f->action == 606 ? 85 : f->action == 614 ? 82 : f->action == 610 ? 80 : f->action == 607 ? 80 : f->action == 608 ? (getenv("NT_S608") ? atoi(getenv("NT_S608")) : 84) : 100000;
                if (!getenv("NT_OLDREG")) {
                    int anykey = 0; for (int q = 0; q < 8; q++) if (f->keys[q]) anykey = 1;
                    if (f->anim.sequence >= 1 && anykey) f->spell_regk = 1; /* empieza al tocar una tecla (press_hechizos2 6270, hechizos2 7431) */
                    if (f->spell_regk && f->spirit < 1000) { f->spirit += 6; if (f->spirit > 1000) f->spirit = 1000; }
                } else
                if (f->spell_t >= start && f->spirit < 1000) { f->spirit += 6; if (f->spirit > 1000) f->spirit = 1000; }
                f->spell_t++;
            }
            if (f->spell_cost) {
                const T123Pose *ps = current_pose(f);
                if (f->action < 600 || f->action >= 700) f->spell_cost = 0;
                else if (ps && ((f->ch == 1 && !getenv("NT_OLDSPEND")) ? ((ps->flags & 0x7040) == 0x7000 && f->anim.pose_frame == 0) /* Sanae: se gastan al empezar la primera pose invulnerable sin el 0x40 (sanae_h202/h205/h207) */
                                : (f->anim.sequence == 0 && (int)f->anim.pose == spend_pose(f) && (int)f->anim.pose_frame == (f->action == 604 || f->action == 606 ? 1 : 0)))) {
                    /* se gastan en cuanto a las poses invulnerables seguidas les quedan 43 pasos o
                       menos (600 y 601: 42 desde su pose 2; 606: 43 un paso después de empezar su pose 6; 608: 40) */
                    f->hand_count -= f->spell_cost;
                    for (int k = 0; k < f->hand_count; k++) f->hand[k] = f->hand[k + f->spell_cost];
                    f->spell_cost = 0;
                    if (f->ch == 1 && f->action == 604) { f->spell_stop_wait = 1; goto spell_stop_later; } /* Sanae 604: las cartas se gastan en el primer paso de la pose y el parón empieza un paso después (sanae_h202 3712) */
                    f->gauge_lock = 100000; /* el medidor no sube mientras dura el hechizo; set_action lo deja en 120 al acabar */
                    f->timestop = 40;
                    f->stop_fresh = 1; /* el rival aún se actualiza en este paso (hechizos2 7369) */
                    stop_set = 1;
                }
                spell_stop_later: ;
            }
            if (f->spell_stop_wait && f->action == 604 && f->anim.pose_frame >= 1) { f->spell_stop_wait = 0; goto spell_stop_now2; }
            if (0) {
                spell_stop_now2:
                f->gauge_lock = 100000; f->timestop = 40; f->stop_fresh = 1; stop_set = 1;
            }
            /* contra la pared: si el que recibe ya estaba pegado a ella y el retroceso lo
               empuja contra la pared, el rival retrocede 0,75 × esa velocidad
               (reimu_umbral5a 1098-1101: 6 → 4,5; 4,5 → 3,375; 3 → 2,25; 1,5 → 1,125) */
            if (f->action != 71) f->wall71 = 0;
            else if (!f->wall71 && f->melee_hit && both[1 - i]->ch == 1 && !getenv("NT_NOW71")) {
                /* 71 lanzado por Sanae que ya estaba en la pared y sigue empujándola: el atacante retrocede 2 una vez (sanae_603 447, igual en sus 20 ciclos) */
                float wx = f->vx * f->dir;
                if ((x0 >= 1240.0f && wx > 0) || (x0 <= 40.0f && wx < 0)) { both[1 - i]->x -= wx > 0 ? 2.0f : -2.0f; f->wall71 = 1; }
            }
            if (f->melee_hit && (f->action == ACT_HIT_LIGHT || f->action == ACT_HIT_MID || f->action == ACT_HIT_HEAVY || (f->action == ACT_HIT_BULLET && both[1 - i]->ch == 1)) && f->vx < 0) { /* solo cuerpo a cuerpo (derribo 678) */
                float wx = f->vx * f->dir; /* velocidad en el mundo */
                if ((x0 >= 1240.0f && wx > 0) || (x0 <= 40.0f && wx < 0)) both[1 - i]->x -= wx * 0.75f;
            }
        }
        /* orden medido: actualiza P1, comprueba sus golpes, actualiza P2, comprueba los suyos.
           */
        if (!f->hitstop) {
            /* el golpe se comprueba con la posición de antes de moverse; si conecta, el
               movimiento de ese paso no se aplica (reimu_umbral5a 834, reimu_cerca 1124) */
            float x1 = f->x, y1 = f->y;
            f->x = x0;
            f->y = y0;
            if (!try_hit(f, both[1 - i], i == 1)) { f->x = x1; f->y = y1; }
        }
        /* los objetos de cada jugador se mueven y golpean justo después de él, antes de que
           el rival se actualice (5C, paso 1360: el muñeco no llega a moverse) */
        if (!getenv("NT_KEEPBOX") || both[1 - i]->hitstop <= 0 || !both[1 - i]->pre_pose) both[1 - i]->pre_pose = current_pose(both[1 - i]); /* prueba: en parón conserva las cajas del último update (wdeck_vs 805) */
        star_run[i] = !f->timestop || stop_set;
        if (star_run[i]) update_objects(f, both[1 - i], i == 1);
        if (updated && f->hitstop <= 0) try_draw(f); /* con parón del atacante el robo espera (alternas 3427) */
    }
    star_mode = 1;
    for (int i = 0; STAR_POST && i < 2; i++) {
        if (!star_run[i]) continue;
        both[1 - i]->pre_pose = current_pose(both[1 - i]);
        update_objects(both[i], both[1 - i], 1);
    }
    star_mode = 0;
    /* al empezar el despertar del rival (98 → 199) su caja de colisión aparece y empuja ese mismo paso (hechizos5 6283) */
    int wake_push = !touching && p2_a0 == 98 && p2->action == 199;
    if (wake_push) { p1->x = clampf(p1->x, 40.0f, 1240.0f); p2->x = clampf(p2->x, 40.0f, 1240.0f); }
    int esc = !getenv("NT_OLDPUSH") && (at_wall0[0] || at_wall0[1]) && pinned_escapes(p1, p2, at_wall0);
    if ((touching && !esc) || wake_push) {
        if (p2->puppet) {
            /* la posición del rival fantasma ya viene empujada: se empuja a Reimu con la que tendría sin empujar
               (la anterior más su velocidad), sin mover al rival (deck_vs 440: 17 de solape, 8,5 cada uno) */
            float px = p2->x;
            p2->x = p2->prev_x + p2->vx * (float)p2->dir;
            resolve_push(p1, p2);
            p2->x = px;
        } else resolve_push(p1, p2);
    }
    p1->x = clampf(p1->x, 40.0f, 1240.0f);
    p2->x = clampf(p2->x, 40.0f, 1240.0f);
    /* tras la pared, otra pasada si uno ya estaba contra ella antes del paso: el otro sale del
       todo (cerca 1138-1140). Si llega a la pared en este mismo paso, no (cerca 1134,
       normales 588) */
    if (touching && (at_wall0[0] || at_wall0[1]) && (getenv("NT_OLDPUSH") || !pinned_escapes(p1, p2, at_wall0))) resolve_push(p1, p2); /* el original no vuelve a separar tras moverse: con los dos moviéndose quedan solapados un paso (cerca 1141) */
}

void trace_header(FILE *out) {
    fprintf(out, "# th123-trace 1 (nativo)\nframe");
    for (int p = 1; p <= 2; p++)
        fprintf(out, "\tp%d.x\tp%d.y\tp%d.vx\tp%d.vy\tp%d.action\tp%d.seq\tp%d.pose\tp%d.hp\tp%d.spirit\tp%d.keys",
                p, p, p, p, p, p, p, p, p, p);
    fputs("\tp1.objs_nativo\tp2.objs_nativo\tp1.cards\tp2.cards\n", out); /* medidor y mazo */ /* otro nombre: trace_diff no las compara */
}

static void row(FILE *out, const Fighter *f) {
    fprintf(out, "\t%.6g\t%.6g\t%.6g\t%.6g\t%d\t%u\t%u\t%d\t%d\t%d,%d,%d,%d,%d,%d,%d,%d", f->x, f->y, f->vx, f->vy,
            f->action, f->anim.sequence, f->anim.pose, f->hp, f->spirit, f->keys[0], f->keys[1], f->keys[2], f->keys[3],
            f->keys[4], f->keys[5], f->keys[6] == 1 ? 4 : f->keys[6], f->keys[7]); /* cambio: el original marca 4 en el paso de la pulsación y luego 2, 3... (4 trazas) */
}

void trace_row(FILE *out, unsigned frame, const Fighter *p1, const Fighter *p2) {
    /* como la recomp: comentario con la cola del mazo en el paso 0 y cada vez que cambia */
    Fighter *fm[2] = {(Fighter *)p1, (Fighter *)p2};
    for (int k = 0; k < 2; k++) {
        if (fm[k]->deck_traced == fm[k]->deck_left + 1) continue;
        fm[k]->deck_traced = fm[k]->deck_left + 1;
        fprintf(out, "# deck p%d frame %u n=%d:", k + 1, frame, fm[k]->deck_left);
        for (int i = 0; i < fm[k]->deck_left; i++) fprintf(out, "%s%d", i ? "," : " ", fm[k]->deck[i]);
        fputs("\n", out);
    }
    fprintf(out, "%u", frame);
    row(out, p1);
    row(out, p2);
    const Fighter *fs[2] = {p1, p2};
    for (int k = 0; k < 2; k++) {
        fputc('\t', out);
        int first = 1;
        for (int i = 0; i < MAX_OBJECTS; i++) {
            const BattleObject *o = &fs[k]->objs[i];
            if (!o->alive) continue;
            fprintf(out, "%s%d:%.6g:%.6g:%.6g", first ? "" : ";", o->action, o->x, o->y, o->speed);
            first = 0;
        }
    }
    for (int k = 0; k < 2; k++) {
        fprintf(out, "\tg=%d;h=", fs[k]->card_gauge);
        for (int i = 0; i < fs[k]->hand_count; i++) fprintf(out, "%s%d", i ? "," : "", fs[k]->hand[i]);
        fprintf(out, ";d=%d", fs[k]->deck_left);
    }
    fputc('\n', out);
}
