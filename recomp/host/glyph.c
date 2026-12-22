#include "glyph.h"
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_SYNTHESIS_H
#include FT_OUTLINE_H
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>

enum { CACHE_LIMIT=8*1024*1024, ENTRY_LIMIT=4096 };
typedef struct Entry {
    struct Entry *next;
    int height, weight, face;
    uint16_t code;
    GlyphMetrics gm;
    uint32_t bytes;
    uint8_t pixels[];
} Entry;
static FT_Library library;
static FT_Face face;
/* v32: extra faces from memory (the English patch's TTF fonts); index 1.. here, 0 is the
   main face. Their data must stay alive: FreeType reads it on every glyph. */
enum { MAX_EXTRA = 40 }; /* the patch's 3 TTF and the MODS menu's fonts (v36) */
static FT_Face extra[MAX_EXTRA];
static char extra_name[MAX_EXTRA][64];
static unsigned extra_count;
static Entry *cache;
static uint32_t cache_bytes, cache_count;
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;

static void clear_cache(void) {
    while (cache) { Entry *p=cache;cache=p->next;free(p); }
    cache_bytes=cache_count=0;
}
int glyph_init(const char *font_path) {
    if (!font_path) return -1;
    pthread_mutex_lock(&lock);
    FT_Library new_library=NULL; FT_Face new_face=NULL;
    if (FT_Init_FreeType(&new_library) || FT_New_Face(new_library,font_path,0,&new_face)
        || FT_Select_Charmap(new_face,FT_ENCODING_UNICODE)) {
        if (new_face) FT_Done_Face(new_face);
        if (new_library) FT_Done_FreeType(new_library);
        pthread_mutex_unlock(&lock);return -1;
    }
    clear_cache();
    if (face) FT_Done_Face(face);
    if (library) FT_Done_FreeType(library);
    library=new_library;face=new_face;
    pthread_mutex_unlock(&lock);return 0;
}
int glyph_add_memory_face(const char *family,const uint8_t *data,uint32_t size) {
    pthread_mutex_lock(&lock);
    int id=-1;
    if (library && extra_count<MAX_EXTRA) {
        FT_Face f=NULL;
        if (!FT_New_Memory_Face(library,data,(FT_Long)size,0,&f)) {
            if (FT_Select_Charmap(f,FT_ENCODING_UNICODE)) FT_Select_Charmap(f,FT_ENCODING_APPLE_ROMAN);
            extra[extra_count]=f;
            snprintf(extra_name[extra_count],sizeof extra_name[0],"%s",family ? family : f->family_name);
            id=(int)++extra_count;
        }
    }
    pthread_mutex_unlock(&lock);return id;
}
/* v36: a face from a file (the MODS menu's fonts); FreeType reads the file as it needs it. */
int glyph_add_file_face(const char *path,const char *name) {
    pthread_mutex_lock(&lock);
    int id=-1;
    for (unsigned i=0;i<extra_count && id<0;++i)
        if (!strcmp(extra_name[i],name)) id=(int)i+1; /* already loaded */
    if (id<0 && library && extra_count<MAX_EXTRA) {
        FT_Face f=NULL;
        if (!FT_New_Face(library,path,0,&f)) {
            if (FT_Select_Charmap(f,FT_ENCODING_UNICODE)) FT_Select_Charmap(f,FT_ENCODING_APPLE_ROMAN);
            extra[extra_count]=f;
            snprintf(extra_name[extra_count],sizeof extra_name[0],"%s",name);
            id=(int)++extra_count;
        }
    }
    pthread_mutex_unlock(&lock);return id;
}
int glyph_find_face(const char *family) {
    if (!family) return 0;
    pthread_mutex_lock(&lock);
    int id=0;
    for (unsigned i=0;i<extra_count && !id;++i)
        if (!strcmp(extra_name[i],family) || !strcmp(extra[i]->family_name,family)) id=(int)i+1;
    pthread_mutex_unlock(&lock);return id;
}
static Entry *raster(int height,int weight,uint16_t code,int face_id) {
    /* v35: a local named 'face' would be in scope in its own initialiser, so the main face
       (Noto, id 0) came from an uninitialised value and FT_Request_Size crashed (any text
       that fell back to Noto with the English patch, th123e-fonts-off.txt, layout off) */
    FT_Face main_face=face;
    FT_Face face=face_id>0 && face_id<=(int)extra_count ? extra[face_id-1] : main_face;
    if (height < -4096 || height > 4096 || (code>=0xd800 && code<=0xdfff)) return NULL;
    int h=height ? height:16;
    FT_Size_RequestRec request={h<0 ? FT_SIZE_REQUEST_TYPE_NOMINAL : FT_SIZE_REQUEST_TYPE_REAL_DIM,
                               0,(FT_Long)(h<0 ? -h:h)*64,0,0};
    if (FT_Request_Size(face,&request)
        || FT_Load_Char(face,code,FT_LOAD_NO_BITMAP|FT_LOAD_TARGET_NORMAL)) return NULL;
    if (weight>=600) FT_GlyphSlot_Embolden(face->glyph);
    else if (!face_id && (h<0 ? -h : h)<=18 && face->glyph->format==FT_GLYPH_FORMAT_OUTLINE) /* Noto only */
        /* The game's small text (14 px) is drawn with MS Gothic, whose bitmaps are crisp; the
           thin Regular weight of Noto at that size spreads each stroke over two columns at
           half coverage and looked washed out once stretched to the Vita's screen. A light
           emboldening (0.375 px) plus the contrast curve below brings it close to that. */
        FT_Outline_Embolden(&face->glyph->outline,24);
    if (FT_Render_Glyph(face->glyph,FT_RENDER_MODE_NORMAL)) return NULL;
    FT_GlyphSlot slot=face->glyph;FT_Bitmap *bitmap=&slot->bitmap;
    if (bitmap->width>4096 || bitmap->rows>4096) return NULL;
    uint32_t pitch=(bitmap->width+3u)&~3u;
    uint32_t bytes=pitch*bitmap->rows;
    if (bytes>CACHE_LIMIT-sizeof(Entry)) return NULL;
    long advance_x=(slot->advance.x+32)/64,advance_y=(slot->advance.y+32)/64;
    if (advance_x<INT16_MIN || advance_x>INT16_MAX || advance_y<INT16_MIN || advance_y>INT16_MAX)
        return NULL;
    if (bytes && (bitmap->pixel_mode!=FT_PIXEL_MODE_GRAY || bitmap->num_grays!=256)) return NULL;
    Entry *entry=calloc(1,sizeof(Entry)+bytes);
    if (!entry) return NULL;
    entry->height=height;entry->weight=weight;entry->code=code;entry->bytes=bytes;entry->face=face_id;
    entry->gm=(GlyphMetrics){bitmap->width,bitmap->rows,slot->bitmap_left,slot->bitmap_top,
                            (int16_t)advance_x,(int16_t)advance_y};
    /* coverage 0..255 -> 4-bit gray 0..16 through a contrast curve (gamma 0.6, gain 1.2):
       the plain linear mapping made thin strokes faint */
    static uint8_t curve[256];
    if (!curve[255]) for (unsigned i=0;i<256;++i) {
        double v=pow(i/255.0,0.6)*1.2; if (v>1.0) v=1.0;
        curve[i]=(uint8_t)(v*16.0+0.5);
    }
    int source_pitch=bitmap->pitch;
    for (unsigned y=0;y<bitmap->rows;++y) {
        const uint8_t *row=bitmap->buffer + (source_pitch<0 ? bitmap->rows-1-y:y)
                                              *(size_t)(source_pitch<0 ? -source_pitch:source_pitch);
        for (unsigned x=0;x<bitmap->width;++x)
            entry->pixels[y*pitch+x]=curve[row[x]];
    }
    return entry;
}
/* v36: the MODS menu's font drawn in place of the original one without moving any text:
   scaled so that its 'H' is as tall as the original's, but smaller when its widest letter
   would not fit in the original's character cell; it advances like the original. */
static FT_Face face_by_id(int id) { return id>0 && id<=(int)extra_count ? extra[id-1] : face; }
static int request(FT_Face f,int h) {
    FT_Size_RequestRec r={h<0 ? FT_SIZE_REQUEST_TYPE_NOMINAL : FT_SIZE_REQUEST_TYPE_REAL_DIM,0,(FT_Long)(h<0 ? -h:h)*64,0,0};
    return FT_Request_Size(f,&r);
}
static long cap_height(FT_Face f,int h) { /* 26.6 */
    if (request(f,h) || FT_Load_Char(f,'H',FT_LOAD_NO_BITMAP)) return 0;
    return f->glyph->metrics.height;
}
static long advance26(FT_Face f,int h,uint16_t code) {
    if (request(f,h) || FT_Get_Char_Index(f,code)==0 || FT_Load_Char(f,code,FT_LOAD_NO_BITMAP)) return -1;
    return f->glyph->advance.x;
}
uint32_t glyph_gray4_fit(int height,int weight,uint16_t code,int face_id,int ref_id,GlyphMetrics *gm,uint8_t *buf,uint32_t size) {
    static struct { int height, face, ref, fitted; } memo[64];
    static unsigned memo_n;
    int h=height ? height:16, fitted=0, cell=0;
    pthread_mutex_lock(&lock);
    for (unsigned i=0;i<memo_n && !fitted;++i)
        if (memo[i].height==h && memo[i].face==face_id && memo[i].ref==ref_id) fitted=memo[i].fitted;
    FT_Face f=face_by_id(face_id), r=face_by_id(ref_id);
    if (!f || !r) { pthread_mutex_unlock(&lock); return UINT32_MAX; }
    if (!fitted) {
        long ref_cap=cap_height(r,h), cap=cap_height(f,h);
        fitted=cap>0 && ref_cap>0 ? (int)((long long)h*ref_cap/cap) : h;
        /* the game draws every character in a cell as wide as the original one (MS Gothic,
           or the patch's monospaced font): the widest letter of the chosen font must fit
           in it, or the next cell cuts it ('Ascension' came out as 'Pscension') */
        long ref_n=advance26(r,h,'n');
        for (int k=0;k<8 && ref_n>0;++k) {
            long widest=0;
            for (const char *p="MWmAw";*p;++p) { long a=advance26(f,fitted,(uint16_t)*p); if (a>widest) widest=a; }
            if (widest<=0 || widest<=ref_n) break;
            fitted=(int)((long long)fitted*ref_n/widest);
        }
        if (!fitted) fitted=h;
        if (memo_n<64) memo[memo_n++]=(typeof(memo[0])){h,face_id,ref_id,fitted};
    }
    long adv=advance26(r,h,code);
    if (adv<0) adv=advance26(r,h,'n');
    cell=adv>0 ? (int)((adv+32)>>6) : 0;
    pthread_mutex_unlock(&lock);
    uint32_t got=glyph_gray4_face(fitted,weight,code,face_id,gm,buf,size); /* fitted keeps the sign of height */
    if (got!=UINT32_MAX && cell) gm->cell_inc_x=(int16_t)cell;
    return got;
}

/* v35: TEXTMETRIC numbers of a face at a size (ascent, descent, average and maximum width),
   for GetTextMetricsA when the English patch's fonts are selected. 0 if unavailable. */
int glyph_face_metrics(int height,int face_id,int out[4]) {
    pthread_mutex_lock(&lock);
    FT_Face f=face_id>0 && face_id<=(int)extra_count ? extra[face_id-1] : face;
    int h=height ? height:16, ok=0;
    FT_Size_RequestRec request={h<0 ? FT_SIZE_REQUEST_TYPE_NOMINAL : FT_SIZE_REQUEST_TYPE_REAL_DIM,
                               0,(FT_Long)(h<0 ? -h:h)*64,0,0};
    if (f && !FT_Request_Size(f,&request)) {
        out[0]=(int)((f->size->metrics.ascender+32)>>6);
        out[1]=(int)((-f->size->metrics.descender+32)>>6);
        out[3]=(int)((f->size->metrics.max_advance+32)>>6);
        out[2]=out[3];
        if (!FT_Load_Char(f,'x',FT_LOAD_NO_BITMAP)) out[2]=(int)((f->glyph->advance.x+32)>>6);
        ok=1;
    }
    pthread_mutex_unlock(&lock);
    return ok;
}
uint32_t glyph_gray4(int height,int weight,uint16_t code,GlyphMetrics *gm,uint8_t *buf,uint32_t size) {
    return glyph_gray4_face(height,weight,code,0,gm,buf,size);
}
uint32_t glyph_gray4_face(int height,int weight,uint16_t code,int face_id,GlyphMetrics *gm,uint8_t *buf,uint32_t size) {
    if (!gm) return UINT32_MAX;
    pthread_mutex_lock(&lock);
    if (!face) { pthread_mutex_unlock(&lock);return UINT32_MAX; }
    Entry **link=&cache;
    while (*link && !((*link)->height==height && (*link)->weight==weight && (*link)->code==code
                      && (*link)->face==face_id))
        link=&(*link)->next;
    Entry *entry=*link;
    if (entry) { *link=entry->next; }
    else {
        entry=raster(height,weight,code,face_id);
        if (!entry) { pthread_mutex_unlock(&lock);return UINT32_MAX; }
        /* LRU: el principio es el mas reciente. Incluye metadatos en el limite. */
        while (cache && (cache_bytes+sizeof(Entry)+entry->bytes>CACHE_LIMIT || cache_count>=ENTRY_LIMIT)) {
            Entry **tail=&cache;
            while ((*tail)->next) tail=&(*tail)->next;
            Entry *old=*tail;*tail=NULL;cache_bytes-=(uint32_t)sizeof(Entry)+old->bytes;
            --cache_count;free(old);
        }
        cache_bytes+=(uint32_t)sizeof(Entry)+entry->bytes;++cache_count;
    }
    entry->next=cache;cache=entry;*gm=entry->gm;
    uint32_t result=entry->bytes;
    if (buf && size) {
        if (size<result) result=UINT32_MAX;
        else if (result) memcpy(buf,entry->pixels,result);
    }
    pthread_mutex_unlock(&lock);return result;
}
#ifdef T123_GLYPH_TEST
uint32_t glyph_test_bytes(void) { return cache_bytes; }
uint32_t glyph_test_count(void) { return cache_count; }
uint32_t glyph_test_entry_size(void) { return sizeof(Entry); }
const char *glyph_test_family(void) { return face ? face->family_name:""; }
int glyph_test_units(void) { return face ? face->units_per_EM:0; }
int glyph_test_ascender(void) { return face ? face->ascender:0; }
int glyph_test_descender(void) { return face ? face->descender:0; }
#endif
