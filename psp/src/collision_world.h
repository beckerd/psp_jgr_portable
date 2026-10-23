#ifndef JGR_COLLISION_WORLD_H
#define JGR_COLLISION_WORLD_H
/* Read-only ABI of collide.c/collision_source.h. Keep these private layouts
   identical: the replay generator fingerprints those original sources. Host
   tests compare this reader with the production loader/query. The ME never
   reads or writes the candidate cache tail, item profiles or CPU caches. */
#include "collide.h"
typedef struct {float low[3];unsigned count;float high[3];unsigned first;} ColPatch;
typedef struct {unsigned short first,patch;short ymin,ymax;unsigned short mask,key;} ColEntry;
#define COL_CANDIDATE_CAPACITY 128
#define COL_CANDIDATE_SLOTS 16
typedef struct {
    int xmin,xmax,zmin,zmax;float ymin,ymax;unsigned mask,count,valid;
    unsigned short ids[COL_CANDIDATE_CAPACITY];
} ColCandidates;
struct ColSource {
    unsigned nworld,npatch,nentry,bytes;int xmin,xmax,zmin,zmax;
    void *data;unsigned *starts;ColPatch *patches;ColEntry *entries;
#ifndef JGR_NO_CANDIDATE_REUSE
    ColCandidates candidates[COL_CANDIDATE_SLOTS];unsigned candidate_next;
#endif
};
struct ColWorldGrid {
    unsigned bytes,words;int active,n,gw,gh;
    unsigned short *rect;
    unsigned *bits;
};
struct ColSurface {
    const ColTri *current,*previous;int n;
    unsigned generation;float low[3],high[3];
};
#endif
