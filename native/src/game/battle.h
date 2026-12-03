/* Simulación de combate nativa (fase 2). Determinista: no depende del render ni del reloj.
 * Cada paso consume la entrada de ese paso. Reglas medidas en trazas de la recomp; ver
 * docs/NATIVE_F2.md. */
#ifndef NT_BATTLE_H
#define NT_BATTLE_H
#include "../res/pattern.h"
#include "input.h"
#include <stdio.h>

enum { MAX_OBJECTS = 64 };
/* objetos del rival fantasma (traza de la recomp): action, secuencia, pose, x, y */
typedef struct { int action, seq, pose; float x, y, vx, vy; } PuppetObject;
typedef struct {
    int valid, action, seq, pose, hp, nobj;
    float x, y, vx, vy;
    PuppetObject obj[64];
} PuppetPending;
/* objeto de un personaje (balas): posición en el mundo, velocidad escalar y dirección */
typedef struct {
    int alive, action;
    float x, y, speed, ux, uy; /* (ux, uy) unitario en el mundo */
    int age, hits, cooldown, since_hit;
    int boost;               /* nació de una habilidad lanzada con carta: +10 % de daño */
    float base_speed; int pseq, ppose; float bx, by, bvx, bvy; int bseq, bpose, bvalid; int cb[4], cbv; int page; const void *cpose; /* caja del paso anterior (objetos fantasma) */         /* objeto fantasma: secuencia y pose que da la traza */
    float ang;                 /* grados (homing de 801) */
} BattleObject;

typedef struct {
    float x, y;
    float vx, vy;            /* vx relativa a la orientación (el juego la guarda así): x += vx * dir */
    int dir;                 /* 1 mirando a la derecha, -1 a la izquierda */
    int action;              /* número de acción del PAT */
    T123Animation anim;      /* secuencia, pose y contadores dentro de la acción */
    int hp, spirit;
    int hp_start;
    int card_gauge, deck_left, hand_count; /* medidor de carta (0..500), mazo restante, cartas en mano */
    int hand[5];
    int deck[20], deck_traced;
    int stop_fresh;          /* el parón de tiempo empezó en este mismo paso */
    int timestop;            /* pasos de parón de tiempo que quedan del hechizo declarado */
    const T123Pose *pre_pose; /* postura con la que los proyectiles del rival comprueban este paso */
    int gauge_lock;          /* pasos que quedan sin que suba el medidor de carta tras un hechizo */
    int card_buf;            /* pasos que sigue guardada la pulsación de carta */
    int regen_t;             /* pasos que quedan del efecto de la carta de sistema 1 (espíritu +10 por paso) */
    int card_boost;          /* nivel de la habilidad en curso si se lanzó con carta (0 sin carta) */
    int skill_variant[4];    /* variante activa de cada ranura (0 básica, 1 cartas 104-107, 2 cartas 108-111) */
    int skill_level[4];      /* nivel de cada ranura (236, 214, 421, 623): sube al usar sus cartas */
    int spell_t;             /* pasos desde que se lanzó el hechizo en curso */
    int spell_regen;         /* el hechizo en curso está devolviendo espíritu (+6 por paso) */
    int spell_stop_wait;     /* Sanae 604: el parón empieza un paso después de gastar las cartas */
    int spell_cost;          /* cartas que gasta el hechizo en curso al llegar a su pose de declaración */ /* cola del mazo (se roba por delante) y tamaño ya trazado */            /* vida al empezar el paso (el factor de vida del daño la usa) */
    int keys[8];             /* como el juego: horizontal, vertical (contadores con signo), A, B, C, D, cambio, carta */
    float opponent_y;        /* altura del rival al empezar el paso */
    float opponent_x; int opponent_action; float prev_vy; int atk_bits; int just_recovered; int weather; int spirit_wait, prac_wait, prac_regen, wall71, untech, untech_on, spin, kanako, graze_fx; int regen_undo; int counter_hit; int guarded; int v825_key; const void *keep_pose; int spell_regk; int ko; int ch; int sg_act, sg_t;        /* posición del rival al empezar el paso */
    int practice;            /* modo Práctica: espíritu y vida se rellenan */
    int hitstop;             /* pasos de parón por impacto que quedan */
    int hit_pose;            /* pose (secuencia*256+pose) que ya golpeó; -1 si ninguna */
    int move_hits;           /* golpes que lleva el movimiento actual */
    int hit_landed;          /* el golpe actual conectó: permite cancelar en cadena */
    int chain_buffered;      /* A pulsada tras conectar: cancela al acabar el parón */
    float combo_rate;
    int combo_flags;         /* +0x4ad del original: cada bit 1/2/4 multiplica el daño por 0,8 */        /* del defensor: multiplicador de daño del combo en curso */
    int combo_hits;
    unsigned step;           /* pasos simulados (para el doble toque) */
    unsigned last_tap_step;
    int last_tap_dir, dash_t;
    float grav;
    float launch_vx;         /* vx del lanzamiento recibido (el rebote en el suelo usa la mitad) */
    int launch_action;
    float land_vy, land_vx;
    int wall_hit;            /* lanzado que tocó la pared: el paso siguiente rebota (78) */           /* vy al caer del lanzamiento (el rebote usa ceil(|vy|)/2) */
    PuppetPending pend;      /* estado del rival fantasma para este paso, ya al final de su actualización */
    float prev_x;            /* rival fantasma: posición del paso anterior */
    float step_x0, step_y0;  /* posición al empezar el paso */
    int puppet;              /* controlado desde fuera (traza de la recomp): no se actualiza, solo golpea */
    int just_hit;
    int melee_hit;           /* el último golpe recibido fue cuerpo a cuerpo (no de un proyectil) */
    int pillar_left, pillar_timer; /* 2C: segmentos del pilar que quedan por lanzar */
    float pillar_x;
    int hold_t, hold_t2;     /* contadores de secuencias en bucle de duración fija */
    float fly_ux, fly_uy;
    T123InputHistory hist;   /* búfer de 90 muestras del original (personaje+0x7b0) */    /* dirección del vuelo (214), fijada al pulsar D */            /* golpeado en este paso sin parón: su primer update no aplica gravedad */       /* reacción de lanzamiento recibida (74, 77...) */              /* gravedad en el aire: la fija cada movimiento y la hereda la caída (9) */
    BattleObject objs[MAX_OBJECTS];
    const T123Pattern *pat;
    T123Sequence seqs[16];
    unsigned seq_count;
} Fighter;

void fighter_init(Fighter *f, const T123Pattern *pat, float x, int dir);
/* un paso de combate: entradas, cada personaje, empuje entre cuerpos, paredes e impactos */
/* baraja los mazos de los dos jugadores como 0x435d80: rng sembrado con la semilla del
   combate, 100 veces cada uno (P1 y luego P2) */
void battle_set_decks(Fighter *p1, Fighter *p2, uint32_t seed, const uint16_t *d1, int n1, const uint16_t *d2, int n2);
/* cola del mazo ya barajada (Práctica: la semilla no se conoce y se toma de la traza) */
void battle_set_deck_order(Fighter *f, const uint16_t *d, int n);
/* modo rival fantasma: fija el estado de f desde la traza (la acción solo se reinicia si cambia) */
void battle_puppet_state(Fighter *f, float x, float y, float vx, float vy, int action, int seq, int pose, int hp, const Fighter *opp);
/* objetos del rival fantasma (traza de la recomp): action, secuencia, pose, x, y */
void battle_puppet_objects(Fighter *f, const PuppetObject *list, int n);
/* deja listo el estado de este paso: se aplica donde el original actualiza al rival */
void battle_puppet_queue(Fighter *f, const PuppetPending *p);
void battle_step(Fighter *p1, Fighter *p2, uint16_t in1, uint16_t in2);
void battle_set_char(Fighter *f, int ch); /* 0 Reimu, 1 Sanae */
extern int (*battle_rand_hook)(int kind, int n); /* aleatorios del 603: el simulador los da desde la traza (-1: usar el RNG) */
void trace_header(FILE *out);
void trace_row(FILE *out, unsigned frame, const Fighter *p1, const Fighter *p2);
#endif
