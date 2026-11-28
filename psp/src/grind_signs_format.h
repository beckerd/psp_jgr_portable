#ifndef JGR_GRIND_SIGNS_FORMAT_H
#define JGR_GRIND_SIGNS_FORMAT_H
#include <stdint.h>
/* Disc-derived GSN1. All integers/floats are little endian; no pointers. */
#define GRIND_SIGN_TYPES 20u
#define GRIND_SIGN_PLACEMENTS 31u
#define GRIND_SIGN_MODELS 36u
#define GRIND_SIGN_LEGACY_MODELS 39u
#define GRIND_SIGN_MAX_KEYS 4096u
#define GRIND_SIGN_SECTORS 81u
#define GRIND_SIGN_VERSION 2u
typedef struct {char magic[4];uint32_t version,types,placements,keys,models,textures,reserved;} GrindSignHeader;
typedef struct {float normal[8];uint32_t cel_color[6];float cel_direction[3];} GrindSignLight;
typedef struct {uint32_t type,near_model,far_model,uv_texture,period,first_key,keys;} GrindSignType;
/* Version 2 retains the source DYN sector in the unused high half of type.
 * Record size and all subsequent offsets remain unchanged. */
typedef struct {uint16_t type,sector;float pos[3];int32_t ang[3];float scale[3];} GrindSignPlacement;
typedef struct {uint32_t time;int32_t u,v;} GrindSignKey;
typedef struct {uint32_t clock,next;int32_t u,v;} GrindSignClock;
/* 0c45d8 applies integer UV deltas before submitting each visible instance.
 * Descriptors AND source meshes are shared by repeated placements. Clock
 * wrap does not reset the accumulated signed-short UV displacement. */
static inline void grind_sign_uv_step(GrindSignClock *c,const GrindSignType *t,const GrindSignKey *keys)
{
    while(c->next<t->keys && keys[c->next].time==c->clock){
        c->u=(int16_t)((uint16_t)c->u+(uint16_t)keys[c->next].u);
        c->v=(int16_t)((uint16_t)c->v+(uint16_t)keys[c->next].v);c->next++;
    }
    if(++c->clock>=t->period)c->clock=c->next=0;
}
#endif
