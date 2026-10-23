#ifndef JGR_SKY_RENDER_JOB_H
#define JGR_SKY_RENDER_JOB_H
#include <stddef.h>
#include "charpose.h"
#include "stage.h"
#define SKY_ME_MODELS 3u
#define SKY_ME_BONES 8u
#define SKY_ME_BATCH_VERTICES 512u
#define SKY_ME_OUTPUT_VERTICES 2048u
#define SKY_ME_DRAWS 16u
typedef struct {unsigned first,count,flags,texture;} SkyMeDraw;
typedef struct {
    Chars bank;
    int models[SKY_ME_MODELS];float roots[SKY_ME_MODELS][16],planes[6][4];
    unsigned count;JgsVert *output;
    /* All fields become private to the worker until DONE/cancel is published. */
    SkyMeDraw draws[SKY_ME_DRAWS];
    CharSampleCursor cursor;
    unsigned model,phase,bone,pass,draw_bone,batch_in_bone,batch,vertex,triangle;
    unsigned nvertices,ndraws,failed;
    /* CPU publishes/reads only the header after the initial ownership transfer.
       Scratch starts on a new cache line and stays private to the ME. */
    float mats[SKY_ME_BONES][16] __attribute__((aligned(64)));
    JgsVert vertices[SKY_ME_BATCH_VERTICES];
    unsigned char outcodes[SKY_ME_BATCH_VERTICES];
} __attribute__((aligned(64))) SkyMeJob;
#define SKY_ME_HEADER_BYTES offsetof(SkyMeJob,mats)
int sky_render_supported(const Chars *,const int models[3],unsigned count);
int sky_render_step(SkyMeJob *);
#endif
