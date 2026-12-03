#include "replay.h"

#include <string.h>

typedef struct { const uint8_t *p; size_t left; int err; } Rd;
static uint32_t rd(Rd *r, unsigned n) {
    if (r->left < n) { r->err = 1; return 0; }
    uint32_t v = 0;
    for (unsigned i = 0; i < n; i++) v |= (uint32_t)r->p[i] << (8 * i);
    r->p += n; r->left -= n;
    return v;
}

/* Disposición observada (todo little endian):
 *   u16 versión (0xd2) | 12 bytes de cabecera
 *   jugador 1: u8 personaje, u8 paleta, u32 n, u16 mazo[n], u8 relleno
 *   2 bytes (inicio del bloque del jugador 2, sin descifrar; la cabecera ya lleva 2 iguales para el 1)
 *   jugador 2: u8 personaje, u8 paleta, u32 n, u16 mazo[n]
 *   6 bytes | u32 semilla | u32 n | u16 entrada[n] */
int replay_parse(Replay *out, const uint8_t *bytes, size_t size) {
    memset(out, 0, sizeof *out);
    Rd r = {bytes, size, 0};
    out->version = (uint16_t)rd(&r, 2);
    if (out->version != 0xd2) return -1;
    for (int i = 0; i < 12; i++) out->header[i] = (uint8_t)rd(&r, 1);
    for (int p = 0; p < 2; p++) {
        RepPlayer *pl = &out->player[p];
        pl->character = (uint8_t)rd(&r, 1);
        pl->palette = (uint8_t)rd(&r, 1);
        uint32_t n = rd(&r, 4);
        if (r.err || n > 255) return -1;
        pl->deck_count = (uint8_t)n;
        for (uint32_t i = 0; i < n; i++) pl->deck[i] = (uint16_t)rd(&r, 2);
        if (p == 0) rd(&r, 3);
    }
    for (int i = 0; i < 6; i++) out->tail[i] = (uint8_t)rd(&r, 1);
    out->seed = rd(&r, 4);
    out->input_count = rd(&r, 4);
    if (r.err || r.left != (size_t)out->input_count * 2) return -1;
    out->inputs = r.p;
    return 0;
}

uint16_t replay_input(const Replay *r, uint32_t i) {
    if (i >= r->input_count) return 0;
    return (uint16_t)(r->inputs[i * 2] | r->inputs[i * 2 + 1] << 8);
}
