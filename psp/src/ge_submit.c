#include <stdint.h>
#include "ge_submit.h"
#include "gpu_replay.h"
#include "rival_probe.h"
#include "ge_list.h"
#if JGR_GPU_REPLAY
static unsigned replay_nested;
void __real_sceGuDrawArray(int,int,int,const void *,const void *);
int __real_sceGuCallList(const void *);
void __wrap_sceGuDrawArray(int primitive,int format,int count,const void *indices,const void *vertices)
{
    if(!replay_nested)gfx_replay_draw(1,primitive,format,count,indices,vertices);
    __real_sceGuDrawArray(primitive,format,count,indices,vertices);
}
int __wrap_sceGuCallList(const void *list)
{
    if(!replay_nested)gfx_replay_draw(2,0,0,0,NULL,list);
    return __real_sceGuCallList(list);
}
#define REPLAY_NEST_BEGIN() (replay_nested++)
#define REPLAY_NEST_END() (replay_nested--)
#else
#define REPLAY_NEST_BEGIN() ((void)0)
#define REPLAY_NEST_END() ((void)0)
#endif
#ifdef __PSP__
#include "ge_matrix.h"
void ge_submit_bone(unsigned bone,const float *m)
{ge_matrix_words(gu_list->current,0x2a,bone*12,m);gu_list->current+=13;}
void ge_submit_model(const float *m)
{ge_matrix_words(gu_list->current,0x3a,0,m);gu_list->current+=13;}
#endif
#if defined(__PSP__) || defined(JGR_TEST_GE_SUBMIT)
static unsigned pending,draws,kicks;
static int aux_batched=1;
void ge_submit_aux_mode(int enabled){aux_batched=!!enabled;}
int ge_submit_aux_batched(void){return aux_batched;}
void ge_submit_aux(int primitive,int format,int count,const void *indices,const void *vertices)
{
    if(aux_batched)ge_submit_draw(primitive,format,count,indices,vertices);
    else sceGuDrawArray(primitive,format,count,indices,vertices);
}
void ge_submit_reset(void){pending=0;rival_probe_reset();}
void ge_submit_profile(unsigned out[2])
{out[0]=draws;out[1]=kicks;draws=kicks=0;}
unsigned ge_submit_count(void){return draws;}
static void submit_call(const void *list,unsigned batches)
{
    list=rival_probe_call(list);
    gfx_replay_draw(2,0,0,0,NULL,list);
    draws++;
#ifndef JGR_IMMEDIATE_GE_SUBMIT
    pending+=batches;
    if(pending<32) {
        uintptr_t address=(uintptr_t)list;
#if defined(__PSP__) || defined(JGR_TEST_GE_COMMANDS)
        /* Same two SDK command words. Publish the cursor once instead of
           entering SendCommandi twice; the existing 32-draw fence remains. */
        unsigned *p=gu_list->current;
        p[0]=0x10000000u|((address>>8)&0x000f0000u);
        p[1]=0x0a000000u|(address&0x00ffffffu);gu_list->current=p+2;
#else
        sceGuSendCommandi(0x10,(address>>8)&0x000f0000u);
        sceGuSendCommandi(0x0a,address&0x00ffffffu);
#endif
        return;
    }
#endif
    pending%=32;kicks++;REPLAY_NEST_BEGIN();sceGuCallList(list);REPLAY_NEST_END();
}
void ge_submit_call(const void *list){submit_call(list,1);}
void ge_submit_city_chain(const void *list,unsigned batches){submit_call(list,batches);}
/* PRIM advances IADDR for indexed geometry, as in sceGuDrawArrayN.
   One stable VADDR and palette cover the whole material packet. */
void ge_submit_runs(int format,const GeIndexRuns *runs,const void *indices,
                    const void *vertices,unsigned index_bytes)
{
#if defined(__PSP__) && !JGR_GPU_REPLAY && !defined(JGR_IMMEDIATE_GE_SUBMIT)
    if(!runs->count)return;
    unsigned *p=gu_list->current;uintptr_t v=(uintptr_t)vertices;
    *p++=0x12000000u|format;
    *p++=0x10000000u|((v>>8)&0x000f0000u);*p++=0x01000000u|(v&0x00ffffffu);
    gu_list->current=p;
    /* Each cached list begins with BASE/IADDR and ends in RET. */
    ge_submit_call(&runs->index_base);(void)indices;(void)index_bytes;
#else
    const unsigned char *idx=indices;
    for(unsigned j=0;j<runs->count;j++) {
        unsigned word=runs->primitives[j],count=word&65535u;
        ge_submit_draw((word>>16)&7u,format,count,idx,vertices);idx+=count*index_bytes;
    }
#endif
}
void ge_submit_draw(int primitive,int format,int count,const void *indices,const void *vertices)
{
    count=rival_probe_draw(count);
    gfx_replay_draw(1,primitive,format,count,indices,vertices);
    draws++;
#ifndef JGR_IMMEDIATE_GE_SUBMIT
    /* Same VTYPE/BASE/IADDR/VADDR/PRIM words as this SDK's DrawArray.
       Updating the kernel stall address for each tiny draw is expensive.
       Keep the direct list and CPU/GE overlap, publishing every 32 draws.
       GetMemory and the ordinary SDK draws may publish sooner; Finish
       always publishes the tail before the existing GE fence/list reuse. */
    if(++pending<32) {
#if defined(__PSP__) || defined(JGR_TEST_GE_COMMANDS)
        unsigned *p=gu_list->current;
        if(format)*p++=0x12000000u|((unsigned)format&0x00ffffffu);
        if(indices) {
            uintptr_t address=(uintptr_t)indices;
            *p++=0x10000000u|((address>>8)&0x000f0000u);
            *p++=0x02000000u|(address&0x00ffffffu);
        }
        if(vertices) {
            uintptr_t address=(uintptr_t)vertices;
            *p++=0x10000000u|((address>>8)&0x000f0000u);
            *p++=0x01000000u|(address&0x00ffffffu);
        }
        *p++=0x04000000u|((((unsigned)primitive<<16)|(unsigned)count)&0x00ffffffu);
        gu_list->current=p;
#else
        if(format)sceGuSendCommandi(0x12,format);
        if(indices) {
            uintptr_t address=(uintptr_t)indices;
            sceGuSendCommandi(0x10,(address>>8)&0x000f0000u);
            sceGuSendCommandi(0x02,address&0x00ffffffu);
        }
        if(vertices) {
            uintptr_t address=(uintptr_t)vertices;
            sceGuSendCommandi(0x10,(address>>8)&0x000f0000u);
            sceGuSendCommandi(0x01,address&0x00ffffffu);
        }
        sceGuSendCommandi(0x04,((unsigned)primitive<<16)|(unsigned)count);
#endif
        return;
    }
#endif
    pending=0;kicks++;
    REPLAY_NEST_BEGIN();sceGuDrawArray(primitive,format,count,indices,vertices);REPLAY_NEST_END();
}
#endif
