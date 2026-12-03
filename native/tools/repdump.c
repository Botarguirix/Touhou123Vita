/* repdump: imprime la cabecera de un .rep de 12.3 y, con --inputs, una línea por
 * palabra de entrada (índice, valor hex, botones). */
#include "../src/game/replay.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *names[] = {"reimu", "marisa", "sakuya", "alice", "patchouli", "youmu", "remilia", "yuyuko",
                              "yukari", "suika", "udonge", "aya", "komachi", "iku", "tenshi", "sanae",
                              "chirno", "meirin", "utsuho", "suwako"};

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "uso: repdump archivo.rep [--inputs]\n"); return 2; }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 1; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc((size_t)n);
    if (!b || fread(b, 1, (size_t)n, f) != (size_t)n) return 1;
    fclose(f);
    Replay r;
    if (replay_parse(&r, b, (size_t)n)) { printf("%s: formato no reconocido\n", argv[1]); return 1; }
    printf("versión 0x%x, cabecera", r.version);
    for (int i = 0; i < 12; i++) printf(" %02x", r.header[i]);
    printf("\n");
    for (int p = 0; p < 2; p++) {
        const RepPlayer *pl = &r.player[p];
        printf("P%d: %s (id %u), paleta %u, mazo %u:", p + 1, pl->character < 20 ? names[pl->character] : "?",
               pl->character, pl->palette, pl->deck_count);
        for (int i = 0; i < pl->deck_count; i++) printf(" %u", pl->deck[i]);
        printf("\n");
    }
    printf("cola");
    for (int i = 0; i < 6; i++) printf(" %02x", r.tail[i]);
    printf(", semilla %08x, %u entradas (%.1f s a 60/s)\n", r.seed, r.input_count, r.input_count / 60.0);
    if (argc > 2 && !strcmp(argv[2], "--inputs")) {
        static const char *bn[10] = {"8", "2", "4", "6", "A", "B", "C", "D", "ch", "sc"};
        for (uint32_t i = 0; i < r.input_count; i++) {
            uint16_t w = replay_input(&r, i);
            printf("%u\t%04x\t", i, w);
            for (int k = 0; k < 10; k++) if (w >> k & 1) printf("%s ", bn[k]);
            printf("\n");
        }
    }
    free(b);
    return 0;
}
