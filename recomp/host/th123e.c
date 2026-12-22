/* English patch (th123e v1.1a, the user's th123e.dat), phase 1: translated resources.
 *
 * The game opens every resource through 0x41C080 (stdcall name, &size, &offset): it
 * looks the name up in the archive index and returns a CreateFileA handle to the DAT,
 * positioned at the entry. Its reader XORs every byte with ((offset >> 1) | 0x23).
 * See docs/TH123E_ANALYSIS.md (T15) for how the original patch DLL serves its ZIP.
 *
 * At start-up th123e.dat (a plain ZIP) is turned into th123e.cache next to it: each
 * entry converted the way the patch DLL does it (PNG -> CV2 32-bit BGRA, cv0/cv1 with
 * the inner text cipher) and then XORed with the key of its own offset in the cache.
 * The intercept answers names found there with a handle to the cache at that offset,
 * opened through the game's own CreateFileA/SetFilePointer imports, so the original
 * reader object works unchanged. Other names go to the original function.
 *
 * Phase 2 (v32): the patch's three TTF fonts are kept in memory and MS Gothic is drawn
 * with MonoSpatialModSWR, as the DLL does (th123e_font_face, used by CreateFontA).
 * Not covered yet: the per-context font switches, the layout tweaks and the 80 strings
 * inside the EXE (docs/TH123E_ANALYSIS.md). */
#include "win32.h"
#include "glyph.h"

#include <png.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#define IAT_CREATE_FILE_A 0x0085709cu
#define IAT_SET_FILE_POINTER 0x00857094u
#define CACHE_MAGIC "T123E-CACHE-1"

typedef struct { char name[96]; uint32_t offset, size; } Entry;

static Entry *entries;
static unsigned entry_count;
static uint32_t cache_path_guest; /* guest copy of the cache path, for CreateFileA */
static GuestFn factory_original;

static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

/* The patch DLL's lookup key: ".cv2" -> ".png", lower case, '/' (and '\') -> '_'. */
static void normalize(const char *in, char *out, size_t size) {
    size_t n = 0;
    for (; in[n] && n + 1 < size; n++) {
        char ch = in[n];
        if (ch >= 'A' && ch <= 'Z') ch = (char)(ch - 'A' + 'a');
        if (ch == '/' || ch == '\\') ch = '_';
        out[n] = ch;
    }
    out[n] = 0;
    if (n >= 4 && !strcmp(out + n - 4, ".cv2")) memcpy(out + n - 4, ".png", 4);
}

static int entry_cmp(const void *a, const void *b) { return strcmp(((const Entry *)a)->name, ((const Entry *)b)->name); }

static const Entry *lookup(const char *name) {
    Entry key;
    normalize(name, key.name, sizeof key.name);
    return entry_count ? bsearch(&key, entries, entry_count, sizeof *entries, entry_cmp) : NULL;
}
/* v32: the user's own replacement images (override/), before the patch and the DAT files */
static Entry *ov_entries;
static unsigned ov_count;
static uint32_t ov_path_guest;
static const Entry *lookup_override(const char *name) {
    Entry key;
    normalize(name, key.name, sizeof key.name);
    return ov_count ? bsearch(&key, ov_entries, ov_count, sizeof *ov_entries, entry_cmp) : NULL;
}

/* -- conversion --------------------------------------------------------------------------- */
typedef struct { const uint8_t *data; size_t size, pos; } PngSource;

static void png_source_read(png_structp png, png_bytep out, png_size_t n) {
    PngSource *s = png_get_io_ptr(png);
    if (s->pos + n > s->size) png_error(png, "truncated");
    memcpy(out, s->data + s->pos, n);
    s->pos += n;
}

/* PNG -> CV2: depth byte 0x20, width, height, width again, 0, then BGRA rows. */
static uint8_t *png_to_cv2(const uint8_t *data, size_t size, size_t *out_size) {
    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    png_infop info = png ? png_create_info_struct(png) : NULL;
    uint8_t *volatile out = NULL;
    png_bytep *volatile rows = NULL;
    if (!info) { png_destroy_read_struct(&png, NULL, NULL); return NULL; }
    PngSource src = {data, size, 0};
    if (setjmp(png_jmpbuf(png))) {
        free(out); free(rows);
        png_destroy_read_struct(&png, &info, NULL);
        return NULL;
    }
    png_set_read_fn(png, &src, png_source_read);
    png_read_info(png, info);
    png_uint_32 w = png_get_image_width(png, info), h = png_get_image_height(png, info);
    int type = png_get_color_type(png, info), depth = png_get_bit_depth(png, info);
    if (type == PNG_COLOR_TYPE_PALETTE) png_set_expand(png);
    if (type == PNG_COLOR_TYPE_GRAY && depth < 8) png_set_expand(png);
    if (png_get_valid(png, info, PNG_INFO_tRNS)) png_set_expand(png);
    if (depth == 16) png_set_strip_16(png);
    if (type == PNG_COLOR_TYPE_GRAY || type == PNG_COLOR_TYPE_GRAY_ALPHA) png_set_gray_to_rgb(png);
    png_set_filler(png, 0xff, PNG_FILLER_AFTER);
    png_set_bgr(png);
    png_read_update_info(png, info);
    *out_size = 17 + (size_t)w * h * 4;
    out = malloc(*out_size);
    rows = malloc(sizeof *rows * (h ? h : 1));
    if (!out || !rows) png_error(png, "out of memory");
    out[0] = 0x20;
    memcpy(out + 1, &w, 4); memcpy(out + 5, &h, 4); memcpy(out + 9, &w, 4);
    memset(out + 13, 0, 4);
    for (png_uint_32 y = 0; y < h; y++) rows[y] = out + 17 + (size_t)y * w * 4;
    png_read_image(png, rows);
    png_destroy_read_struct(&png, &info, NULL);
    free(rows);
    return out;
}

/* The inner cipher the game's text readers undo (patch DLL 0x65782938). */
static void cv_encrypt(uint8_t *p, size_t n) {
    uint8_t a = 0x8b, b = 0x71;
    for (size_t i = 0; i < n; i++) {
        p[i] ^= a;
        a = (uint8_t)(a + b);
        b = (uint8_t)(b - 0x6b);
    }
}

static uint8_t *inflate_raw(const uint8_t *in, size_t in_size, size_t out_size) {
    uint8_t *out = malloc(out_size ? out_size : 1);
    z_stream z;
    memset(&z, 0, sizeof z);
    if (!out || inflateInit2(&z, -MAX_WBITS) != Z_OK) { free(out); return NULL; }
    z.next_in = (Bytef *)in; z.avail_in = (uInt)in_size;
    z.next_out = out; z.avail_out = (uInt)out_size;
    int r = inflate(&z, Z_FINISH);
    inflateEnd(&z);
    if (r != Z_STREAM_END || z.total_out != out_size) { free(out); return NULL; }
    return out;
}

static uint8_t *read_file(const char *path, size_t *size) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *data = n > 0 ? malloc((size_t)n) : NULL;
    if (data && fread(data, 1, (size_t)n, f) != (size_t)n) { free(data); data = NULL; }
    fclose(f);
    *size = data ? (size_t)n : 0;
    return data;
}

/* -- fonts (phase 2) ------------------------------------------------------------------------- */
enum { MAX_TTF = 4 };
static struct { char family[64]; uint8_t *data; uint32_t size; } ttf[MAX_TTF];
static unsigned ttf_count;
static int fonts_off;

/* The ZIP's .ttf entries, inflated and kept (FreeType reads them on every glyph). */
static void extract_fonts(const uint8_t *zip, size_t zip_size) {
    size_t eocd = zip_size >= 22 ? zip_size - 22 : 0;
    while (eocd > 0 && le32(zip + eocd) != 0x06054b50u) eocd--;
    if (le32(zip + eocd) != 0x06054b50u) return;
    unsigned count = le16(zip + eocd + 10);
    size_t dir = le32(zip + eocd + 16);
    for (unsigned i = 0; i < count && dir + 46 <= zip_size && ttf_count < MAX_TTF; i++) {
        const uint8_t *c = zip + dir;
        if (le32(c) != 0x02014b50u) break;
        unsigned method = le16(c + 10), name_len = le16(c + 28), extra = le16(c + 30), comment = le16(c + 32);
        size_t csize = le32(c + 20), usize = le32(c + 24), local = le32(c + 42);
        char name[256] = "";
        memcpy(name, c + 46, name_len < 255 ? name_len : 255);
        dir += 46 + name_len + extra + comment;
        size_t len = strlen(name);
        if (len <= 4 || strcmp(name + len - 4, ".ttf") || local + 30 > zip_size) continue;
        const uint8_t *data = zip + local + 30 + le16(zip + local + 26) + le16(zip + local + 28);
        if (data + csize > zip + zip_size) continue;
        uint8_t *raw = method == 0 ? malloc(usize ? usize : 1) : method == 8 ? inflate_raw(data, csize, usize) : NULL;
        if (!raw) continue;
        if (method == 0) memcpy(raw, data, usize);
        snprintf(ttf[ttf_count].family, sizeof ttf[0].family, "%.*s", (int)(len - 4), name);
        ttf[ttf_count].data = raw;
        ttf[ttf_count].size = (uint32_t)usize;
        ttf_count++;
    }
    trace("# th123e: %u fonts kept for the GDI text", ttf_count);
}

/* CreateFontA's face name -> glyph.c face (0 = Noto). The DLL puts MonoSpatialModSWR in
   place of every "ＭＳ ゴシック" (cp932 82 6C 82 72 ...). Called with FreeType up. */
int th123e_font_face(const char *gdi_face) {
    static int added = 0, mono = 0;
    if (fonts_off || !ttf_count) return 0;
    if (!added) {
        added = 1;
        for (unsigned i = 0; i < ttf_count; i++) {
            int id = glyph_add_memory_face(ttf[i].family, ttf[i].data, ttf[i].size);
            trace("# th123e: font %s -> glyph face %d", ttf[i].family, id);
        }
        mono = glyph_find_face("MonoSpatialModSWR");
    }
    if (!strncmp(gdi_face, "\x82\x6c\x82\x72", 4)) return mono;
    /* phase 3: the faces the patch's font hooks put in by name */
    if (!strcmp(gdi_face, "Bitstream Vera Sans Mono")) return glyph_find_face("VeraMono");
    return glyph_find_face(gdi_face);
}

/* -- phase 3 (v33): th123e.dll's code patches ------------------------------------------------ */
/* Where the DLL patches the game's code, the generated C has both versions and runs the
   patched one while t123e_on is set (recomp/lift/lifter.py, tools/th123e_lift_table.py).
   The patched code points into the DLL (English strings, font names, two doubles) and
   calls its font hooks; the DLL's image is copied into guest memory (t123e_dll) and the
   hooks are implemented here at their DLL addresses. Needs the user's th123e.dll next to
   th123e.dat; th123e-layout-off.txt keeps the original code. */
enum { DLL_BASE = 0x65780000u, DLL_SIZE_FILE = 243200 };
#define DLLP(va) (t123e_dll + ((uint32_t)(va) - DLL_BASE))
enum { RT_FACE_43D7AB, RT_FACE_438532, RT_SIZE_4385DA, RT_SPACE_4385FE };
static const uint32_t MONO = 0x657aa01cu, WINTER = 0x657ab41cu, VERA = 0x657ab81cu;

static void guest_strcpy(uint32_t dst, uint32_t src) {
    uint32_t i = 0;
    do wr8(dst + i, rd8(src + i)); while (rd8(src + i++) && i < 64);
}
static void call_original(Cpu *c, uint32_t va) { /* on the hooked caller's own stack */
    GuestFn fn = guest_lifted(va);
    if (fn) fn(c);
    else guest_fault(c, va, "th123e hook: original not lifted");
}
static void size_and_face(uint32_t face, uint32_t size, uint32_t spacing) {
    t123e_rt[RT_FACE_438532] = DLLP(face);
    t123e_rt[RT_SIZE_4385DA] = size;
    t123e_rt[RT_SPACE_4385FE] = spacing;
}
static void hook_43d760(Cpu *c) { /* 0x65781EC4, through the pointer at 0x859564 */
    t123e_rt[RT_FACE_43D7AB] = DLLP(WINTER);
    call_original(c, 0x0043d760u);
    t123e_rt[RT_FACE_43D7AB] = DLLP(MONO);
}
static void hook_437cb0(Cpu *c) { /* 0x65781F22: only when the second argument's low byte is set */
    int on = rd32(c->esp.d + 8) & 0xFF;
    if (on) size_and_face(WINTER, 0xF, 1);
    call_original(c, 0x00437cb0u);
    if (on) size_and_face(MONO, 0x10, 0);
}
static void hook_438450(Cpu *c) { size_and_face(VERA, 0xF, 1); call_original(c, 0x00438450u); size_and_face(MONO, 0x10, 0); }
static void hook_438500(Cpu *c) { size_and_face(VERA, 0xF, 1); call_original(c, 0x00438500u); size_and_face(MONO, 0x10, 0); }
static void hook_443ef0(Cpu *c) { /* 0x6578221A: the face name buffer at 0x89A504 */
    guest_strcpy(0x0089a504u, DLLP(VERA));
    call_original(c, 0x00443ef0u);
    guest_strcpy(0x0089a504u, DLLP(MONO));
}
static void hook_4050a0(Cpu *c) { /* 0x65782272: the text block (third argument) has its own face and size */
    uint32_t block = rd32(c->esp.d + 12);
    guest_strcpy(block + 0xC, DLLP(VERA));
    wr32(block + 0x114, 0x10);
    call_original(c, 0x004050a0u);
    guest_strcpy(block + 0xC, DLLP(MONO));
    wr32(block + 0x114, 0x10);
}

/* -- phase 3b (v34): the rest of the DLL's hooks, as it runs them ------------------------------ */
static void pop_args(Cpu *c, unsigned bytes) { c->esp.d += 4 + bytes; } /* return address + stdcall args */

/* 0x6578218C, from 0x436753 (stdcall, 1 argument: the text object): the width of a text
   box from its characters instead of "length x 8, at most 0x110". 7 px a character (5 when
   the text has "<story>", plus 3), tags <...> not counted, "<a>" ends the count. */
static void hook_text_width(Cpu *c) {
    uint32_t obj = rd32(c->esp.d + 4);
    uint32_t text = rd32(obj + 0x14) > 0xF ? rd32(obj + 4) : obj + 4; /* as the DLL tests it */
    int story = 0;
    for (uint32_t p = text; rd8(p) && !story; p++) {
        static const char tag[] = "<story>";
        unsigned k = 0;
        while (tag[k] && rd8(p + k) == (uint8_t)tag[k]) k++;
        story = !tag[k];
    }
    uint32_t per = story ? 5 : 7, extra = story ? 3 : 0, n = 0, p = text;
    while (rd8(p)) {
        if (rd8(p) != '<') { n++; p++; continue; }
        uint32_t start = ++p;
        while (rd8(p) && rd8(p) != '>') p++;
        int closed = rd8(p) != 0;
        if (rd8(start) == 'a' && p - start == 1) break; /* "<a>": the rest is not measured */
        if (closed) p++;
    }
    c->eax.d = n * per + extra;
    pop_args(c, 4);
}

/* 0x65781396, from the CRT's token splitter at 0x82112A (stdcall: the caller's frame and the
   text): "\," is a literal comma when the comma is a separator (the backslash is removed and
   the line shifted left up to its end); otherwise the separator bit of the character. */
static void hook_csv_escape(Cpu *c) {
    uint32_t frame = rd32(c->esp.d + 4), text = rd32(c->esp.d + 8), map = frame - 0x24;
    uint8_t ch = rd8(text);
    uint32_t bit;
    if (ch == '\\' && rd8(text + 1) == ',' && (rd8(map + 5) & 0x10)) {
        for (uint32_t d = text;; d++) {
            uint8_t next = rd8(d + 1);
            wr8(d, next);
            if (!next || next == '\n' || next == '\r') break;
        }
        bit = 0;
    } else {
        bit = (uint32_t)(int32_t)(int8_t)rd8(map + (ch >> 3)) & (1u << (ch & 7));
    }
    c->edx.d = text;
    c->eax.d = bit;
    pop_args(c, 8);
}

/* 0x6578131A, from 0x40F5FF in place of "lea ecx, [esp+0x68]; call 0x40FC00" (append one
   character): \' \" \\ and \, become the character itself, the backslash skipped; Shift-JIS
   double bytes are left alone. Returns the (maybe advanced) text pointer, ret 0x18. */
static int sjis_trail;
static void hook_text_escape(Cpu *c) {
    uint32_t sp = c->esp.d, text = rd32(sp + 4), frame_esp = rd32(sp + 8);
    uint32_t a1 = rd32(sp + 12), a2 = rd32(sp + 16), a3 = rd32(sp + 20), a4 = rd32(sp + 24);
    uint32_t ch = a4 & 0xFF;
    if ((ch - 0x80u) <= 0x20u || ch > 0xDF) sjis_trail = 1;          /* lead byte */
    else if (sjis_trail) sjis_trail = 0;                             /* its trail byte */
    else if (ch == '\\') {
        uint8_t next = rd8(text + 1);
        if (next == '\'' || next == '"' || next == '\\' || next == ',') { a4 = (a4 & ~0xFFu) | next; text++; }
    }
    uint32_t args[4] = {a1, a2, a3, a4};
    c->ecx.d = frame_esp + 0x68;
    guest_invoke(c, 0x0040fc00u, 4, args);
    c->eax.d = text;
    c->esp.d = sp;
    pop_args(c, 0x18);
}

/* 0x657813F6, in place of "call 0x411E20" at 0x4129F6 (eax: the text object): at least 2 in
   +0x134 (then 1 in +0x124) before the original runs with the same arguments. */
static void hook_text_spacing(Cpu *c) {
    uint32_t obj = c->eax.d;
    if (rd32(obj + 0x134) <= 1) { wr32(obj + 0x134, 2); wr32(obj + 0x124, 1); }
    call_original(c, 0x00411e20u);
}

/* 0x657820F8, in place of the CRT sprintf at 0x81FE2A (cdecl): its fourth argument loses
   its <...> tags first (as the DLL copies it: after a tag the next character is copied
   without looking for another one). */
static void hook_sprintf_tags(Cpu *c) {
    uint32_t slot = c->esp.d + 16, src = rd32(slot), len = 0, has_tag = 0;
    while (rd8(src + len)) { has_tag |= rd8(src + len) == '<'; len++; }
    uint32_t buf = has_tag && len <= 0x3FE ? heap_alloc(0x400, 0) : 0;
    if (buf) {
        uint32_t s = src, d = buf;
        for (;;) {
            if (rd8(s) == '<') {
                while (rd8(s) && rd8(s) != '>') s++;
                if (rd8(s)) s++;
            }
            uint8_t ch = rd8(s);
            wr8(d, ch);
            if (!ch) break;
            d++; s++;
        }
        wr32(slot, buf);
    }
    call_original(c, 0x0081fe2au);
    if (buf) { wr32(slot, src); heap_free(buf); }
}

/* 0x657812F4, from the block at 0x44EEA3 (thiscall, 2 floats): the same virtual call
   (vtable +0x1C) with the second coordinate moved by the DLL's constant at 0x657B19F8. */
static void hook_text_position(Cpu *c) {
    uint32_t self = c->ecx.d, sp = c->esp.d, a1 = rd32(sp + 4), a2 = rd32(sp + 8), kbits = rd32(DLLP(0x657b19f8u));
    float y, k;
    memcpy(&y, &a2, 4);
    memcpy(&k, &kbits, 4);
    y -= k;
    uint32_t args[2] = {a1, 0};
    memcpy(&args[1], &y, 4);
    guest_invoke(c, rd32(rd32(self) + 0x1c), 2, args);
    c->esp.d = sp;
    pop_args(c, 8);
}

static int load_patch_code(void) {
    char path[1100];
    snprintf(path, sizeof path, "%s/th123e-layout-off.txt", host_data_dir);
    FILE *off = fopen(path, "rb");
    if (off) { fclose(off); trace("# th123e: code patches off (th123e-layout-off.txt)"); return 0; }
    snprintf(path, sizeof path, "%s/th123e.dll", host_data_dir);
    size_t size = 0;
    uint8_t *file = read_file(path, &size);
    if (!file) { trace("# th123e: no th123e.dll, layout and EXE strings stay as in the original"); return 0; }
    int ok = 0;
    uint32_t pe = size > 0x40 ? le32(file + 0x3C) : 0;
    if (size == DLL_SIZE_FILE && pe + 0xF8 < size && le32(file + pe) == 0x4550u && le32(file + pe + 0x34) == DLL_BASE) {
        uint32_t image_size = le32(file + pe + 0x50), headers = le32(file + pe + 0x54);
        unsigned sections = le16(file + pe + 6), opt = le16(file + pe + 0x14);
        uint32_t guest = heap_alloc(image_size, 0);
        if (guest) {
            memset(G(guest), 0, image_size);
            memcpy(G(guest), file, headers < size ? headers : size);
            ok = 1;
            for (unsigned i = 0; i < sections; i++) {
                const uint8_t *sh = file + pe + 0x18 + opt + i * 40;
                uint32_t va = le32(sh + 12), raw = le32(sh + 16), at = le32(sh + 20);
                if (va + raw > image_size || at + raw > size) { ok = 0; break; }
                memcpy(G(guest + va), file + at, raw);
            }
            if (ok) t123e_dll = guest;
        }
    }
    free(file);
    if (!ok) { trace("# th123e: %s is not th123e.dll v1.1a, code patches off", path); return 0; }
    t123e_rt[RT_FACE_43D7AB] = t123e_rt[RT_FACE_438532] = DLLP(MONO);
    t123e_rt[RT_SIZE_4385DA] = 0x10;
    t123e_rt[RT_SPACE_4385FE] = 0;
    wr32(0x00859564u, 0x65781ec4u); /* the DLL's data patch: this pointer goes to its hook */
    guest_intercept(0x65781ec4u, hook_43d760);
    guest_intercept(0x65781f22u, hook_437cb0);
    guest_intercept(0x65781fccu, hook_438450);
    guest_intercept(0x65782062u, hook_438500);
    guest_intercept(0x6578221au, hook_443ef0);
    guest_intercept(0x65782272u, hook_4050a0);
    guest_intercept(0x6578218cu, hook_text_width);
    guest_intercept(0x65781396u, hook_csv_escape);
    guest_intercept(0x6578131au, hook_text_escape);
    guest_intercept(0x657813f6u, hook_text_spacing);
    guest_intercept(0x657820f8u, hook_sprintf_tags);
    guest_intercept(0x657812f4u, hook_text_position);
    t123e_on = 1;
    trace("# th123e: code patches on (DLL image at guest %08x)", t123e_dll);
    return 1;
}

/* -- override/ (v32) ------------------------------------------------------------------------- */
/* PNG files in <data>/override/ named like the patch's entries (the resource path in lower
   case with '/' as '_' and .png for .cv2, e.g. data_scene_title_2_title.png) replace that
   resource. They are the user's own files; override.cache is rebuilt from them at every
   start, in the same layout as th123e.cache. */
#include <dirent.h>
/* Two folders: <data>/override (the user's, first) and, on the Vita, app0:assets/override
   (images packed into the VPK by build_vita.py); a name in the first hides the second. */
static void build_overrides(void) {
    char dirs[2][1100], cache_path[1100];
    snprintf(dirs[0], sizeof dirs[0], "%s/override", host_data_dir);
#ifdef __vita__
    snprintf(dirs[1], sizeof dirs[1], "app0:assets/override");
#else
    dirs[1][0] = 0;
#endif
    snprintf(cache_path, sizeof cache_path, "%s/override.cache", host_data_dir);
    enum { MAX_OV = 64 };
    Entry *list = calloc(MAX_OV, sizeof *list);
    uint8_t **payload = calloc(MAX_OV, sizeof *payload);
    unsigned n = 0;
    for (unsigned k = 0; k < 2 && list && payload; k++) {
    DIR *d = dirs[k][0] ? opendir(dirs[k]) : NULL;
    if (!d) continue;
    const char *dir_path = dirs[k];
    struct dirent *de;
    while (n < MAX_OV && (de = readdir(d))) {
        size_t len = strlen(de->d_name);
        if (len <= 4 || len >= sizeof list[0].name || strcmp(de->d_name + len - 4, ".png")) continue;
        char key[96];
        normalize(de->d_name, key, sizeof key);
        int seen = 0;
        for (unsigned i = 0; i < n && !seen; i++) seen = !strcmp(list[i].name, key);
        if (seen) continue;
        char path[1400];
        snprintf(path, sizeof path, "%s/%s", dir_path, de->d_name);
        size_t size = 0, out_size = 0;
        uint8_t *png = read_file(path, &size);
        uint8_t *out = png ? png_to_cv2(png, size, &out_size) : NULL;
        free(png);
        if (!out) { trace("# override: cannot decode %s", de->d_name); continue; }
        normalize(de->d_name, list[n].name, sizeof list[n].name);
        list[n].size = (uint32_t)out_size;
        payload[n++] = out;
        trace("# override: %s from %s", list[n - 1].name, dir_path);
    }
    closedir(d);
    }
    uint32_t offset = (uint32_t)(sizeof CACHE_MAGIC + 8 + (size_t)n * sizeof *list);
    for (unsigned i = 0; i < n; i++) { /* the DAT cipher, keyed by where it sits in the cache */
        list[i].offset = offset;
        uint8_t key = (uint8_t)((offset >> 1) | 0x23);
        for (size_t k = 0; k < list[i].size; k++) payload[i][k] ^= key;
        offset += list[i].size;
    }
    FILE *f = n ? fopen(cache_path, "wb") : NULL;
    int ok = f != NULL;
    if (f) {
        uint32_t head[2] = {0, n};
        ok = fwrite(CACHE_MAGIC, 1, sizeof CACHE_MAGIC, f) == sizeof CACHE_MAGIC && fwrite(head, 4, 2, f) == 2 &&
             fwrite(list, sizeof *list, n, f) == n;
        for (unsigned i = 0; ok && i < n; i++) ok = fwrite(payload[i], 1, list[i].size, f) == list[i].size;
        ok = fclose(f) == 0 && ok;
    }
    for (unsigned i = 0; i < n; i++) free(payload[i]);
    free(payload);
    if (ok) {
        qsort(list, n, sizeof *list, entry_cmp);
        ov_entries = list;
        ov_count = n;
        for (unsigned i = 0; i < n; i++) trace("# override: %s (%u bytes)", list[i].name, list[i].size);
    } else {
        free(list);
        if (n) trace("# override: cannot write %s", cache_path);
    }
}

/* -- cache ---------------------------------------------------------------------------------- */
/* Layout: magic, zip size (u32), entry count (u32), entries (name[96], offset, size),
   then the payloads. Rebuilt when missing or made from a different th123e.dat. */
static int load_cache(const char *path, uint32_t zip_size) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    char magic[sizeof CACHE_MAGIC];
    uint32_t head[2];
    int ok = fread(magic, 1, sizeof magic, f) == sizeof magic && !memcmp(magic, CACHE_MAGIC, sizeof magic) &&
             fread(head, 4, 2, f) == 2 && head[0] == zip_size && head[1] && head[1] < 4096;
    if (ok) {
        entries = calloc(head[1], sizeof *entries);
        ok = entries && fread(entries, sizeof *entries, head[1], f) == head[1];
        if (ok) entry_count = head[1];
    }
    fclose(f);
    return ok;
}

static int build_cache(const char *zip_path, const char *cache_path, const uint8_t *zip, size_t zip_size) {
    /* end of central directory: the last 22+ bytes */
    size_t eocd = zip_size >= 22 ? zip_size - 22 : 0;
    while (eocd > 0 && le32(zip + eocd) != 0x06054b50u) eocd--;
    if (le32(zip + eocd) != 0x06054b50u) { trace("# th123e: %s is not a ZIP", zip_path); return 0; }
    unsigned count = le16(zip + eocd + 10);
    size_t dir = le32(zip + eocd + 16);
    Entry *list = calloc(count ? count : 1, sizeof *list);
    uint8_t **payload = calloc(count ? count : 1, sizeof *payload);
    unsigned n = 0, skipped = 0;
    uint32_t offset = (uint32_t)(sizeof CACHE_MAGIC + 8 + (size_t)count * sizeof *list);
    for (unsigned i = 0; i < count && dir + 46 <= zip_size; i++) {
        const uint8_t *c = zip + dir;
        if (le32(c) != 0x02014b50u) break;
        unsigned method = le16(c + 10), name_len = le16(c + 28), extra = le16(c + 30), comment = le16(c + 32);
        size_t csize = le32(c + 20), usize = le32(c + 24), local = le32(c + 42);
        char name[256] = "";
        memcpy(name, c + 46, name_len < 255 ? name_len : 255);
        dir += 46 + name_len + extra + comment;
        if (local + 30 > zip_size) { skipped++; continue; }
        const uint8_t *data = zip + local + 30 + le16(zip + local + 26) + le16(zip + local + 28);
        if (data + csize > zip + zip_size) { skipped++; continue; }
        size_t len = strlen(name);
        if (len > 4 && !strcmp(name + len - 4, ".ttf")) continue; /* fonts: a later phase */
        uint8_t *raw = method == 0 ? malloc(usize ? usize : 1) : method == 8 ? inflate_raw(data, csize, usize) : NULL;
        if (raw && method == 0) memcpy(raw, data, usize);
        if (!raw) { skipped++; continue; }
        size_t out_size = usize;
        uint8_t *out = raw;
        if (len > 4 && !strcmp(name + len - 4, ".png")) {
            out = png_to_cv2(raw, usize, &out_size);
            free(raw);
            if (!out) { trace("# th123e: cannot decode %s", name); skipped++; continue; }
        } else if (len > 4 && (!strcmp(name + len - 4, ".cv0") || !strcmp(name + len - 4, ".cv1"))) {
            cv_encrypt(out, out_size);
        }
        uint8_t key = (uint8_t)((offset >> 1) | 0x23);
        for (size_t k = 0; k < out_size; k++) out[k] ^= key;
        normalize(name, list[n].name, sizeof list[n].name);
        list[n].offset = offset;
        list[n].size = (uint32_t)out_size;
        payload[n++] = out;
        offset += (uint32_t)out_size;
    }
    /* payload order must match the offsets, so sort a copy of the index only */
    FILE *f = fopen(cache_path, "wb");
    int ok = f != NULL;
    if (f) {
        uint32_t head[2] = {(uint32_t)zip_size, n};
        Entry *sorted = malloc(sizeof *sorted * (n ? n : 1));
        memcpy(sorted, list, sizeof *sorted * n);
        qsort(sorted, n, sizeof *sorted, entry_cmp);
        /* the header reserves room for all ZIP entries; unused slots stay zero */
        Entry *slots = calloc(count ? count : 1, sizeof *slots);
        memcpy(slots, sorted, sizeof *sorted * n);
        ok = fwrite(CACHE_MAGIC, 1, sizeof CACHE_MAGIC, f) == sizeof CACHE_MAGIC &&
             fwrite(head, 4, 2, f) == 2 && fwrite(slots, sizeof *slots, count, f) == count;
        for (unsigned i = 0; ok && i < n; i++)
            ok = fwrite(payload[i], 1, list[i].size, f) == list[i].size;
        ok = fclose(f) == 0 && ok;
        free(slots);
        entries = sorted;
        entry_count = ok ? n : 0;
    }
    for (unsigned i = 0; i < n; i++) free(payload[i]);
    free(payload);
    free(list);
    trace("# th123e: cache %s built: %u resources (%u skipped)%s", cache_path, n, skipped, ok ? "" : " - write FAILED");
    return ok;
}

/* -- intercept ------------------------------------------------------------------------------ */
static uint32_t call_import(Cpu *c, uint32_t slot, unsigned argc, const uint32_t *argv) {
    uint32_t esp = c->esp.d;
    for (unsigned i = argc; i-- > 0;) push32(c, argv[i]);
    push32(c, GUEST_RETURN_SENTINEL);
    guest_call_import(c, slot);
    c->esp.d = esp;
    return c->eax.d;
}

static void factory(Cpu *c) {
    uint32_t name = rd32(c->esp.d + 4), size_out = rd32(c->esp.d + 8), offset_out = rd32(c->esp.d + 12);
    char text[256];
    unsigned n = 0;
    for (; n + 1 < sizeof text && rd8(name + n); n++) text[n] = (char)rd8(name + n);
    text[n] = 0;
    const Entry *e = lookup_override(text);
    uint32_t path_guest = ov_path_guest;
    if (!e) { e = lookup(text); path_guest = cache_path_guest; }
    if (n > 4 && !strcmp(text + n - 4, ".pat"))
        trace("# resource %s (%s), thread %08x", text, e ? "th123e" : "dat", rd32(c->fs_base + 0x24));
    if (!e) {
        factory_original(c);
        if ((strstr(text, "select/character") && !strstr(text, "name_")) || strstr(text, ".pal"))
            trace("# resource %s -> handle %08x size %u", text, c->eax.d, size_out ? rd32(size_out) : 0);
        /* debug: how many of a palette's 256 colours have the A1R5G5B5 alpha bit */
        uint32_t handle = c->eax.d, saved = c->eax.d;
        if (strstr(text, ".pal") && handle && handle != 0xffffffffu && rd32(size_out) == 513) {
            uint32_t offset = rd32(offset_out), buf = heap_alloc(520, 0), got = heap_alloc(4, 0);
            uint32_t read_args[5] = {handle, buf, 513, got, 0};
            call_import(c, 0x00857098u /* ReadFile */, 5, read_args);
            uint32_t seek_args[4] = {handle, offset, 0, 0};
            call_import(c, IAT_SET_FILE_POINTER, 4, seek_args);
            uint8_t key = (uint8_t)((offset >> 1) | 0x23);
            unsigned opaque = 0, zero = 0;
            for (unsigned k = 0; k < 256; k++) {
                uint16_t v = (uint16_t)((rd8(buf + 1 + 2 * k) ^ key) | (rd8(buf + 2 + 2 * k) ^ key) << 8);
                opaque += v >> 15;
                zero += v == 0;
            }
            trace("# palette %s: bpp byte %u, %u of 256 colours with alpha bit, %u zero (read %u)", text,
                  rd8(buf) ^ key, opaque, zero, rd32(got));
            heap_free(buf);
            heap_free(got);
            c->eax.d = saved;
        }
        return;
    }
    /* CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, NORMAL, NULL) */
    uint32_t open_args[7] = {path_guest, 0x80000000u, 1, 0, 3, 0x80, 0};
    uint32_t handle = call_import(c, IAT_CREATE_FILE_A, 7, open_args);
    if (handle == 0xffffffffu) { factory_original(c); return; }
    uint32_t seek_args[4] = {handle, e->offset, 0, 0};
    call_import(c, IAT_SET_FILE_POINTER, 4, seek_args);
    wr32(size_out, e->size);
    wr32(offset_out, e->offset);
    c->eax.d = handle;
    c->esp.d += 4 + 12;
}

void th123e_init(void) {
    char zip_path[1100], cache_path[1100];
    snprintf(zip_path, sizeof zip_path, "%s/th123e.dat", host_data_dir);
    snprintf(cache_path, sizeof cache_path, "%s/th123e.cache", host_data_dir);
    size_t zip_size = 0;
    factory_original = guest_lifted(0x0041c080u);
    build_overrides();
    if (ov_count && factory_original) {
        static const char ov_name[] = "override.cache";
        ov_path_guest = heap_alloc(sizeof ov_name, 0);
        memcpy(G(ov_path_guest), ov_name, sizeof ov_name);
        guest_intercept(0x0041c080u, factory);
    }
    uint8_t *zip = read_file(zip_path, &zip_size);
    if (!zip) { trace("# th123e: no %s, game stays in Japanese", zip_path); return; }
    if (!load_cache(cache_path, (uint32_t)zip_size)) build_cache(zip_path, cache_path, zip, zip_size);
    else trace("# th123e: cache %s: %u resources", cache_path, entry_count);
    char off_path[1100];
    snprintf(off_path, sizeof off_path, "%s/th123e-fonts-off.txt", host_data_dir);
    FILE *off = fopen(off_path, "rb");
    fonts_off = off != NULL;
    if (off) fclose(off);
    if (!fonts_off) extract_fonts(zip, zip_size);
    else trace("# th123e: patch fonts off (th123e-fonts-off.txt), GDI text stays in Noto");
    free(zip);
    if (!entry_count || !factory_original) return;
    load_patch_code();
    static const char guest_name[] = "th123e.cache";
    cache_path_guest = heap_alloc(sizeof guest_name, 0);
    memcpy(G(cache_path_guest), guest_name, sizeof guest_name);
    guest_intercept(0x0041c080u, factory);
}
