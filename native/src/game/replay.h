/* Lector de replays .rep de Touhou 12.3 (versión 0xd2). Formato deducido de los
 * replays del usuario; ver docs/NATIVE_F1.md para el grado de confianza de cada campo. */
#ifndef NT_REPLAY_H
#define NT_REPLAY_H
#include <stddef.h>
#include <stdint.h>

/* bits de cada palabra de entrada (inferidos por frecuencia; confirmar con el oráculo) */
enum {
    REP_UP = 1u << 0, REP_DOWN = 1u << 1, REP_LEFT = 1u << 2, REP_RIGHT = 1u << 3,
    REP_A = 1u << 4, REP_B = 1u << 5, REP_C = 1u << 6, REP_D = 1u << 7,
    REP_CHANGE = 1u << 8, REP_SPELL = 1u << 9,
};

typedef struct {
    uint8_t character, palette;
    uint8_t deck_count;
    uint16_t deck[255];
} RepPlayer;

typedef struct {
    uint16_t version;
    uint8_t header[12];       /* bytes 0x02..0x0d: modo y opciones, sin descifrar */
    RepPlayer player[2];
    uint8_t tail[6];          /* tras los mazos: escenario/música entre ellos, sin confirmar */
    uint32_t seed;            /* semilla del generador aleatorio (inferido) */
    uint32_t input_count;
    const uint8_t *inputs;    /* input_count palabras u16 LE, dentro del búfer original */
} Replay;

/* 0 = bien; el Replay apunta dentro de bytes, que debe seguir vivo */
int replay_parse(Replay *out, const uint8_t *bytes, size_t size);
uint16_t replay_input(const Replay *r, uint32_t index);
#endif
