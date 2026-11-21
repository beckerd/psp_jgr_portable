#ifndef JGR_ACTOR_RENDER_JOB_H
#define JGR_ACTOR_RENDER_JOB_H
#include "charpose.h"
#define ACTOR_ME_MAX_ACTORS 4u
#define ACTOR_ME_MAX_BONES 64u
#define ACTOR_ME_MAX_BATCHES 128u
#define ACTOR_ME_WORK_BYTES 2048u
/* Material/image state, unweighted VTYPE, addresses and PRIM. */
#define ACTOR_ME_BATCH_WORDS 17u
#define ACTOR_ME_VERTICES_PER_CHUNK 32u
typedef struct {float u,v;unsigned color;float x,y,z;} ActorMeVertex;
typedef char ActorMeVertexSize[(sizeof(ActorMeVertex)==24)?1:-1];
typedef struct {
    const void *vertices,*indices,*palette,*pixels;
    unsigned short bones[8],count,nvert,nidx,triangles,flags,tex,width,height;
    unsigned strip,source;
    unsigned short wrap,clut_blocks;
    /* A zero count keeps skinning this part but defers its draw to the
       last part of an adjacent material run. Indices are immutable/cache-owned. */
    unsigned short draw_nidx,draw_back;
} ActorMeBatch;
typedef struct {
    const Chars *bank;
    const ActorMeBatch *batches;
    float (*mats)[16];ActorMeVertex *out;unsigned *commands;
    float root[16],frame;int motion;unsigned model,nbatches;
    unsigned visible,words,vertices,draws;
} ActorMeEntry;
typedef struct {
    ActorMeEntry entry[ACTOR_ME_MAX_ACTORS];
    float planes[6][4];CharSampleCursor cursor;
    float skin[8][12]; /* GE's truncated affine palette; poses stay full precision. */
    unsigned count,next,phase,bone,batch,words,vertex;
    int have_planes,nocull,hullcw,texture,cull,face,last_texture;
} __attribute__((aligned(64))) ActorMeJob;
int actor_render_step(ActorMeJob *);
#endif
