#ifndef JGR_GARAGE_SHADOW_JOB_H
#define JGR_GARAGE_SHADOW_JOB_H
#include "garage_shadow.h"
#include "charpose.h"

typedef struct {
    unsigned resident,motion;float frame,x,y,z;int yaw;
} GarageShadowActor;
typedef struct __attribute__((aligned(64))) {
    GarageShadow shadow;
    Chars bank;
    GarageShadowActor actors[15];
    unsigned count,actor,node;
    int frustum,exact;
    float planes[6][4],view[16],root[16],direction[3],light[3],matrices[64][16];
    CharSampleCursor cursor;
} GarageShadowJob;
void garage_shadow_job_start(GarageShadowJob *,const GarageShadow *,const Chars *,const float view[16]);
int garage_shadow_job_step(void *,GarageShadowSubmit,void *);
#endif
