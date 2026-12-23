#ifndef T123_GLYPH_H
#define T123_GLYPH_H
#include <stdint.h>
typedef struct {
    uint32_t black_box_x, black_box_y;
    int32_t origin_x, origin_y;
    int16_t cell_inc_x, cell_inc_y;
} GlyphMetrics;
/* Un rostro global protegido por mutex; init correcto invalida la cache previa.
 * Enlazar FreeType y pthread. La fuente la suministra el host. */
int glyph_init(const char *font_path);
uint32_t glyph_gray4(int height, int weight, uint16_t code, GlyphMetrics *gm,
                     uint8_t *buf, uint32_t size);
/* v32: more faces from memory (the data must stay alive); returns their id (>= 1) or -1.
   glyph_find_face: the id of a face by family name, 0 (the main face) if none. */
int glyph_add_memory_face(const char *family, const uint8_t *data, uint32_t size);
int glyph_find_face(const char *family);
int glyph_face_metrics(int height, int face_id, int out[4]); /* ascent, descent, avg, max */
int glyph_add_file_face(const char *path, const char *name);              /* v36: MODS fonts */
uint32_t glyph_gray4_fit(int height, int weight, uint16_t code, int face_id, int ref_id,
                         GlyphMetrics *gm, uint8_t *buf, uint32_t size);   /* face_id fitted to ref_id */
uint32_t glyph_gray4_face(int height, int weight, uint16_t code, int face_id, GlyphMetrics *gm,
                          uint8_t *buf, uint32_t size);
/* v42: face ids from here on are the console's own fonts (recomp/vita/pvf_vita.c):
   bold, regular, narrow and serif. 'cap' is the height wanted for 'H', 'cell' the advance. */
enum { GLYPH_SYSTEM_FACE = 1000 };
uint32_t pvf_gray4(int style, int cap, int cell, uint16_t code, GlyphMetrics *gm, uint8_t *buf, uint32_t size);
#endif
