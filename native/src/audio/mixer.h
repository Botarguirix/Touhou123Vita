#ifndef NT_MIXER_H
#define NT_MIXER_H
#include <stddef.h>
#include <stdint.h>
typedef struct { int16_t *pcm; uint32_t frames, channels, rate; } MixSound;
int mix_sound_from_cv3(const unsigned char *bytes, size_t size, MixSound *out);
void mix_sound_free(MixSound *s);
void mix_play(const MixSound *s, int volume); /* volumen 0..256; no bloquea */
void mix_fill(int16_t *out, int frames);      /* la llama el hilo de audio */
void mix_stats(uint32_t *periods, uint32_t *peak_voices);
#endif
