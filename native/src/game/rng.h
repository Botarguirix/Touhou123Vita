/* Generador aleatorio global del original: MT19937 estándar (0x409890 siembra, 0x4098d0
 * genera) y rand(n) de 0x4099f0 = genrand / (0xFFFFFFFF / n). */
#ifndef NT_RNG_H
#define NT_RNG_H
#include <stdint.h>
void rng_seed(uint32_t seed);
uint32_t rng_next(void);
uint32_t rng_below(uint32_t n);
#endif
