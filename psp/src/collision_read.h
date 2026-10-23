#ifndef JGR_COLLISION_READ_H
#define JGR_COLLISION_READ_H
#include "collide.h"
#include "source_probe.h"
/* Resumable scalar query. Owns all scratch, borrows immutable geometry,
   never touches CPU collision caches, counters, VFPU or OS services. */
typedef struct {
    const Collision *world;SourceProbe probe;
    float low[3],high[3],best,height;
    int phase,x,z,xmin,xmax,zmax,cell,at,end,slot,triangle;
    unsigned entry,entry_end,first,last,word,bits;
} ColReadGround;
void col_read_ground_begin(ColReadGround *,const Collision *,float,float,float);
int col_read_ground_step(ColReadGround *); /* at most 32 traversal/test steps */
#endif
