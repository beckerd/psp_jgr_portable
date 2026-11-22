#ifndef JGR_CITY_COLLISION_H
#define JGR_CITY_COLLISION_H
#include "collide.h"

/* Benten DYN type 11 uses five kind-4, attribute-25 actor bodies.
   048ce8 -> 08d96c registers them with 0b6d5c. The prepared city bank
   also contains their synthesized box faces, all with walkable material
   32. Keep their logical IDs, but leave them out of world queries. */
static inline void city_collision_finish_grid(Collision *c,int stage)
{
    if(stage!=3 || !c->source || c->items || !c->cellstart || !c->cellidx)return;
    /* Only legacy DYN analytic boxes use an all-mask solid here. Type
       11 keeps contact material 32; the other two DYN types using that
       material (16 and 17) already have live street prop owners. Native
       solid banks carry item metadata and omit analytic bodies. */
    int write=0,cells=c->gw*c->gh;
    for(int cell=0;cell<cells;cell++) {
        int begin=c->cellstart[cell],end=c->cellstart[cell+1];
        c->cellstart[cell]=write;
        for(int at=begin;at<end;at++) {
            int id=col_grid_index(c,at);
            const ColTri *tri,*previous;
            if(id<c->nbase && col_contact(c,id,&tri,&previous)==1 &&
               tri->src==2 && tri->surf==32 && tri->mask==0xffffu && !tri->dbl)continue;
            if(c->index16)((unsigned short *)c->cellidx)[write]=(unsigned short)id;
            else ((int *)c->cellidx)[write]=id;
            write++;
        }
    }
    c->cellstart[cells]=write;
}

static inline int city_collision_load(Collision *c,const char *path,int stage)
{
    int error=col_load(c,path);
    if(!error)city_collision_finish_grid(c,stage);
    return error;
}

static inline int city_collision_rebuild(Collision *c,int stage)
{
    int error=col_rebuild(c);
    if(!error)city_collision_finish_grid(c,stage);
    return error;
}

static inline void city_collision_reset(Collision *c,int stage)
{
    if(c->ntri==c->nbase)return;
    col_reset_extra(c);
    city_collision_finish_grid(c,stage);
}
#endif
