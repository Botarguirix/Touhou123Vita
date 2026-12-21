/* v31: native Read method of the game's DAT reader (0x41C1F0, thiscall, ret 8).
 *
 * The Vita profile of a fight's load (33 s, every guest thread waiting but the loader)
 * put the loading thread 57 % in ReadFile and 32 % in this method: after ReadFile it
 * XORs the buffer byte by byte with the entry's key, which as translated code is a
 * guest load, a guest store and the flags for every byte. It is reached only through
 * the reader's vtable (0x871490), so guest_intercept replaces it without relifting.
 *
 * The original, for this = esi and the arguments (buffer, count):
 *   end = [esi+0x0C] + [esi+0x10]; if end < [esi+0x14] + count: count = end - [esi+0x14]
 *   ReadFile([esi+4], buffer, count, &[esi+8], NULL)
 *   if [esi+8] == 0: return AL = 0
 *   [esi+0x14] += [esi+8]; buffer[0..count) ^= [esi+0x18]; return AL = 1
 * The XOR runs over `count`, not over the bytes read, as in the original. EAX keeps the
 * original's upper bits (ReadFile's result, or the count); ECX/EDX are left as the
 * original leaves them. dat-reader-off.txt (or T123_DAT_READER_OFF on PC) keeps the
 * translated method. */
#include "win32.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define IAT_READ_FILE 0x00857098u

static uint32_t call_import(Cpu *c, uint32_t slot, unsigned argc, const uint32_t *argv) {
    uint32_t esp = c->esp.d;
    for (unsigned i = argc; i-- > 0;) push32(c, argv[i]);
    push32(c, GUEST_RETURN_SENTINEL);
    guest_call_import(c, slot);
    c->esp.d = esp;
    return c->eax.d;
}

static void xor_bytes(uint8_t *p, uint32_t n, uint8_t key) {
    uint32_t k4 = key * 0x01010101u;
    while (n && ((uintptr_t)p & 3)) { *p++ ^= key; n--; }
    for (; n >= 16; n -= 16, p += 16) {
        uint32_t *w = (uint32_t *)p;
        w[0] ^= k4; w[1] ^= k4; w[2] ^= k4; w[3] ^= k4;
    }
    for (; n >= 4; n -= 4, p += 4) *(uint32_t *)p ^= k4;
    while (n--) *p++ ^= key;
}

static void dat_read(Cpu *c) {
    uint32_t self = c->ecx.d, buffer = rd32(c->esp.d + 4), count = rd32(c->esp.d + 8);
    uint32_t base = rd32(self + 0x0C), size = rd32(self + 0x10), pos = rd32(self + 0x14);
    if (base + size < pos + count)
        count = base - pos + size;
    uint32_t read_args[5] = {rd32(self + 4), buffer, count, self + 8, 0};
    uint32_t ok = call_import(c, IAT_READ_FILE, 5, read_args);
    uint32_t got = rd32(self + 8);
    c->edx.d = pos;
    if (!got) {
        c->ecx.d = size;
        c->eax.d = ok & 0xFFFFFF00u;
    } else {
        wr32(self + 0x14, pos + got);
        uint8_t key = rd8(self + 0x18);
        if (count) {
            xor_bytes(G(buffer), count, key);
            c->ecx.d = (size & 0xFFFFFF00u) | key;
        } else {
            c->ecx.d = size;
        }
        c->eax.d = (count & 0xFFFFFF00u) | 1;
    }
    c->esp.d += 4 + 8; /* ret 8 */
}

void dat_reader_init(void) {
#ifdef __vita__
    FILE *f = fopen("ux0:data/touhou123vita/dat-reader-off.txt", "rb");
    int off = f != NULL;
    if (f) fclose(f);
#else
    int off = getenv("T123_DAT_READER_OFF") != NULL;
#endif
    trace("# DAT reader: %s", off ? "translated (dat-reader-off.txt)" : "native read + XOR (dat-reader-off.txt turns it off)");
    if (!off) guest_intercept(0x0041c1f0u, dat_read);
}
