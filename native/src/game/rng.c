#include "rng.h"
static uint32_t mt[624];
static int mi = 625; /* sin sembrar: como el original, siembra con 0x1571 */
void rng_seed(uint32_t s) {
    mt[0] = s;
    for (int i = 1; i < 624; i++) mt[i] = 1812433253u * (mt[i - 1] ^ (mt[i - 1] >> 30)) + (uint32_t)i;
    mi = 624;
}
uint32_t rng_next(void) {
    if (mi >= 624) {
        if (mi == 625) rng_seed(0x1571);
        for (int k = 0; k < 624; k++) {
            uint32_t y = (mt[k] & 0x80000000u) | (mt[(k + 1) % 624] & 0x7fffffffu);
            mt[k] = mt[(k + 397) % 624] ^ (y >> 1) ^ ((y & 1) ? 0x9908b0dfu : 0);
        }
        mi = 0;
    }
    uint32_t y = mt[mi++];
    y ^= y >> 11;
    y ^= (y << 7) & 0x9d2c5680u;
    y ^= (y << 15) & 0xefc60000u;
    return y ^ (y >> 18);
}
uint32_t rng_below(uint32_t n) { return n ? rng_next() / (0xffffffffu / n) : 0; }
