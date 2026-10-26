#include <assert.h>
#include <stdio.h>
#define JGR_GPU_REPLAY 1
#define JGR_VIEW_CAPTURE 1
#define JGR_FPS_LOGGING 1
#define JGR_TEST_GE_SUBMIT 1
#define JGR_GE_SUBMIT_H
#include "gpu_replay.h"
static unsigned observed,real_draws,real_calls,commands;
void gfx_replay_draw(unsigned kind,unsigned primitive,unsigned format,unsigned count,const void *i,const void *v)
{assert((kind==1 && primitive==3 && format==7 && count==12) || kind==2);assert(!i && v);observed++;}
static void sceGuSendCommandi(unsigned op,unsigned value){(void)op;(void)value;commands++;}
void __real_sceGuDrawArray(int p,int f,int n,const void *i,const void *v)
{assert(p==3 && f==7 && n==12 && !i && v);real_draws++;}
int __real_sceGuCallList(const void *p){assert(p);real_calls++;return 99;}
void ge_submit_draw(int,int,int,const void *,const void *);
#define sceGuDrawArray __wrap_sceGuDrawArray
#define sceGuCallList __wrap_sceGuCallList
#include "../src/ge_submit.c"
int main(void)
{
    for(unsigned i=0;i<65;i++)ge_submit_draw(3,7,12,NULL,(void *)0x8000);
    assert(observed==65 && real_draws==2 && commands>0);
    ge_submit_reset();for(unsigned i=0;i<65;i++)ge_submit_call((void *)0x9000);
    assert(observed==130 && real_calls==2);
    ge_submit_aux_mode(0);ge_submit_aux(3,7,12,NULL,(void *)0x8000);
    assert(observed==131 && real_draws==3);
    sceGuDrawArray(3,7,12,NULL,(void *)0x8000);assert(sceGuCallList((void *)0x9000)==99);
    assert(observed==133 && real_draws==4 && real_calls==3 && !replay_nested);
    puts("GE replay observer checks passed: direct, batched, SDK kick, auxiliary and CALL observed once");
}
