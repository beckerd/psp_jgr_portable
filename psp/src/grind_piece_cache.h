#ifndef JGR_GRIND_PIECE_CACHE_H
#define JGR_GRIND_PIECE_CACHE_H
#include "charanim.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifndef JGR_GRIND_PIECE_REUSE
#define JGR_GRIND_PIECE_REUSE 0
#endif

/* A cache belongs to one sign bank after its load-time material preparation.
   Each core owns its own storage. Only pre-clip, single-owner world vertices
   enter the cache. The caller copies hits into its current frame's buffer
   before sorting, clipping or GE submission. */
enum { GRIND_PIECE_SETS=32, GRIND_PIECE_WAYS=4, GRIND_PIECE_VERTICES=1024,
       GRIND_PIECE_MAX_VERTICES=64, GRIND_PIECE_VERTEX_BYTES=24 };

typedef struct {
    const JgcBatch *batch;
    unsigned start;
    unsigned char placement,lit;
    float matrix[12]; /* affine rows actually used for position and lighting */
    CharLight light;
} GrindPieceEntry;

typedef struct GrindPieceCache {
    GrindPieceEntry sets[GRIND_PIECE_SETS][GRIND_PIECE_WAYS];
    unsigned char victim[GRIND_PIECE_SETS];
    unsigned cursor,hits,reused_vertices;
    unsigned char data[GRIND_PIECE_VERTICES*GRIND_PIECE_VERTEX_BYTES];
} GrindPieceCache;
#define GRIND_PIECE_CACHE_BYTES ((sizeof(GrindPieceCache)+63u)&~(size_t)63u)

static inline GrindPieceCache *grind_piece_cache_create(void)
{return JGR_GRIND_PIECE_REUSE ? calloc(1,sizeof(GrindPieceCache)):NULL;}

/* The material merger already builds this directory for frustum checks.
   Its optional-allocation fallback can still render every source batch. */
static inline int grind_piece_owner(const Chars *c,const JgcChar *ch,const JgcBatch *b)
{
    if(!c->batch_owner_offsets || c->vert_stride!=40 || c->lighting ||
       !b->n_vert || b->n_vert>GRIND_PIECE_MAX_VERTICES || (b->flags&2048) ||
       (!(b->flags&8) && ((b->flags>>12)&3)==2))return -1;
    unsigned i=(unsigned)(b-c->batch),first=c->batch_owner_offsets[i];
    if(c->batch_owner_offsets[i+1]!=first+1)return -1;
    const unsigned short *owners=(const void *)(c->batch_owner_offsets+c->h->n_batches+1);
    return owners[first]<ch->nbones ? owners[first]:0;
}

static inline unsigned grind_piece_set(unsigned placement,const JgcBatch *b)
{
    return (b->vert_off^(placement*7u))&(GRIND_PIECE_SETS-1);
}
static inline int grind_piece_live(const GrindPieceCache *cache,const GrindPieceEntry *e)
{return e->batch && cache->cursor-e->start<=GRIND_PIECE_VERTICES;}

static inline int grind_piece_read(GrindPieceCache *cache,unsigned placement,const JgcBatch *b,
                                   const float matrix[16],const CharLight *light,void *dest)
{
    if(!cache || placement>=31 || !b->n_vert || b->n_vert>GRIND_PIECE_MAX_VERTICES)return 0;
    unsigned set=grind_piece_set(placement,b);
    for(unsigned way=0;way<GRIND_PIECE_WAYS;way++) {
        const GrindPieceEntry *e=&cache->sets[set][way];
        if(e->batch!=b || e->placement!=placement || !grind_piece_live(cache,e))continue;
        if(e->lit!=!!light || memcmp(e->matrix,matrix,sizeof e->matrix) ||
           (light && memcmp(&e->light,light,sizeof e->light)))return 0;
        unsigned offset=(e->start%GRIND_PIECE_VERTICES)*GRIND_PIECE_VERTEX_BYTES;
        memcpy(dest,cache->data+offset,b->n_vert*GRIND_PIECE_VERTEX_BYTES);
        cache->hits++;cache->reused_vertices+=b->n_vert;
        return 1;
    }
    return 0;
}
static inline void grind_piece_store(GrindPieceCache *cache,unsigned placement,const JgcBatch *b,
                                     const float matrix[16],const CharLight *light,const void *src)
{
    if(!cache || placement>=31 || !b->n_vert || b->n_vert>GRIND_PIECE_MAX_VERTICES)return;
    /* Preserve the subtraction-based lifetime test even on a long session. */
    if(cache->cursor>UINT32_MAX-2*GRIND_PIECE_VERTICES){
        memset(cache->sets,0,sizeof cache->sets);cache->cursor=0;
    }
    unsigned set=grind_piece_set(placement,b);
    GrindPieceEntry *e=NULL;
    for(unsigned way=0;way<GRIND_PIECE_WAYS;way++){
        GrindPieceEntry *p=&cache->sets[set][way];
        if(p->batch==b && p->placement==placement){e=p;break;}
        if(!e && !grind_piece_live(cache,p))e=p;
    }
    if(!e){e=&cache->sets[set][cache->victim[set]];cache->victim[set]=(cache->victim[set]+1)%GRIND_PIECE_WAYS;}
    if(e->batch!=b || e->placement!=placement || !grind_piece_live(cache,e)){
        unsigned tail=GRIND_PIECE_VERTICES-cache->cursor%GRIND_PIECE_VERTICES;
        if(tail<b->n_vert)cache->cursor+=tail;
        e->start=cache->cursor;cache->cursor+=b->n_vert;
    }
    e->batch=NULL; /* publish identity only after key and data are complete */
    unsigned offset=(e->start%GRIND_PIECE_VERTICES)*GRIND_PIECE_VERTEX_BYTES;
    memcpy(cache->data+offset,src,b->n_vert*GRIND_PIECE_VERTEX_BYTES);
    memcpy(e->matrix,matrix,sizeof e->matrix);
    e->placement=placement;e->lit=!!light;
    if(light)memcpy(&e->light,light,sizeof e->light);
    e->batch=b;
}

#if JGR_GRIND_PIECE_REUSE
void chars_grind_piece_scope(GrindPieceCache *cache,unsigned placement);
#else
static inline void chars_grind_piece_scope(GrindPieceCache *cache,unsigned placement)
{(void)cache;(void)placement;}
#endif
#endif
