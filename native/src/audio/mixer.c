/* Mezclador: voces PCM16 (formato CV3 = WAVEFORMATEX + tamaño + datos) remuestreadas
 * a 48 kHz estéreo. El hilo principal no toma ningún cerrojo: deja órdenes en una
 * cola de un productor y un consumidor que el hilo de audio vacía al mezclar. */
#include "mixer.h"

#include <stdlib.h>
#include <string.h>

enum { VOICES = 16, QUEUE = 64, OUT_RATE = 48000 };
typedef struct { const MixSound *s; uint32_t pos_fx; uint32_t step_fx; int vol; } Voice; /* pos 16.16 */
static Voice voices[VOICES];
static struct { const MixSound *s; int vol; } queue[QUEUE];
static volatile unsigned q_head, q_tail;
static volatile uint32_t mixed_periods, peak_voices;

int mix_sound_from_cv3(const unsigned char *p, size_t size, MixSound *out) {
    memset(out, 0, sizeof *out);
    if (size < 22) return -1;
    unsigned fmt = p[0] | p[1] << 8, ch = p[2] | p[3] << 8, bits = p[14] | p[15] << 8;
    uint32_t rate = p[4] | p[5] << 8 | p[6] << 16 | (uint32_t)p[7] << 24;
    uint32_t len = p[18] | p[19] << 8 | p[20] << 16 | (uint32_t)p[21] << 24;
    if (fmt != 1 || bits != 16 || (ch != 1 && ch != 2) || !rate || len > size - 22) return -1;
    out->frames = len / (2 * ch);
    out->channels = ch;
    out->rate = rate;
    out->pcm = malloc(len ? len : 2);
    if (!out->pcm) return -1;
    memcpy(out->pcm, p + 22, len);
    return 0;
}
void mix_sound_free(MixSound *s) { free(s->pcm); memset(s, 0, sizeof *s); }

void mix_play(const MixSound *s, int volume) {
    unsigned h = q_head, next = (h + 1) % QUEUE;
    if (next == q_tail || !s || !s->pcm) return; /* cola llena: se descarta */
    queue[h].s = s;
    queue[h].vol = volume;
    __sync_synchronize();
    q_head = next;
}

void mix_fill(int16_t *out, int frames) {
    while (q_tail != q_head) {
        unsigned t = q_tail;
        __sync_synchronize();
        for (int i = 0; i < VOICES; i++) if (!voices[i].s) {
            voices[i].s = queue[t].s;
            voices[i].vol = queue[t].vol;
            voices[i].pos_fx = 0;
            voices[i].step_fx = (uint32_t)(((uint64_t)queue[t].s->rate << 16) / OUT_RATE);
            break;
        }
        q_tail = (t + 1) % QUEUE;
    }
    static int32_t acc[4096 * 2];
    if (frames > 4096) frames = 4096;
    memset(acc, 0, (size_t)frames * 2 * sizeof acc[0]);
    unsigned active = 0;
    for (int v = 0; v < VOICES; v++) {
        Voice *vc = &voices[v];
        if (!vc->s) continue;
        active++;
        const MixSound *s = vc->s;
        for (int i = 0; i < frames; i++) {
            uint32_t f = vc->pos_fx >> 16;
            if (f >= s->frames) { vc->s = NULL; break; }
            int l, r;
            if (s->channels == 1) l = r = s->pcm[f];
            else { l = s->pcm[f * 2]; r = s->pcm[f * 2 + 1]; }
            acc[i * 2] += l * vc->vol >> 8;
            acc[i * 2 + 1] += r * vc->vol >> 8;
            vc->pos_fx += vc->step_fx;
        }
    }
    for (int i = 0; i < frames * 2; i++) {
        int32_t x = acc[i];
        out[i] = (int16_t)(x > 32767 ? 32767 : x < -32768 ? -32768 : x);
    }
    mixed_periods++;
    if (active > peak_voices) peak_voices = active;
}

void mix_stats(uint32_t *periods, uint32_t *peak) { *periods = mixed_periods; *peak = peak_voices; }
