#ifndef T123_PATTERN_H
#define T123_PATTERN_H
#include "resources.h"
#include "animation.h"
#define T123_BOX_LIMIT 16
#define T123_POSE_EFFECT_BYTES 30
typedef struct {int32_t left,up,right,down;} T123Box;
typedef struct {
 uint16_t image,duration,damage,chip,hit_stop,enemy_stun,block_stun;
 int16_t tx,ty,tw,th;
 int16_t ox,oy;
 uint32_t flags,attack_flags;
 unsigned collision_count,hurt_count,attack_count;
 T123Box collision[T123_BOX_LIMIT];
 T123Box hurt[T123_BOX_LIMIT],attack[T123_BOX_LIMIT];
 int32_t attack_rot[T123_BOX_LIMIT][4]; uint8_t attack_has_rot[T123_BOX_LIMIT]; /* 16 bytes extra por caja de ataque: caja girada ya hecha (f_00465e10) */
 uint8_t effect_data[T123_POSE_EFFECT_BYTES];
 uint8_t raw40[40]; /* bloque de impacto sin interpretar (nativo) */
 uint8_t has_blend; uint8_t blend[16]; /* render group 2: opciones de mezcla (modo, color, escala, giro) */
} T123Pose;
typedef struct {int32_t action;uint16_t index,move_lock,action_lock;T123Sequence sequence;T123Pose *poses;} T123Move;
typedef struct {int32_t action,target;} T123Alias;
typedef struct {
 uint32_t image_count,move_count,alias_count;char (*images)[129];T123Move *moves;T123Alias *aliases;
} T123Pattern;
int t123_pattern_decode(const unsigned char *bytes,size_t size,T123Pattern *out);
void t123_pattern_free(T123Pattern *pattern);
int t123_resource_pattern(T123Resources *bank,const char *name,T123Pattern *out);
const T123Move *t123_pattern_move(const T123Pattern *pattern,int action,unsigned sequence);
unsigned t123_pattern_variant_count(const T123Pattern *pattern,int action);
/* Copy one action's ordered PAT sequence chain into caller-owned descriptors.
   Returns the sequence count, 0 if absent, or -1 if capacity/indexing is invalid. */
int t123_pattern_sequences(const T123Pattern *pattern,int action,T123Sequence *out,unsigned capacity);
const T123Move *t123_pattern_best_attack(const T123Pattern *pattern,int action,unsigned *variant_index);
#endif
