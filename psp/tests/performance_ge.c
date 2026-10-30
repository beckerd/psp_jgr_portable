/* Compare direct command writes against the installed SDK command sequence,
   including mixed draws/CALLs, observer nesting and publication cadence. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#undef JGR_DIAGNOSTICS
#define JGR_DIAGNOSTICS 1
#define JGR_GPU_REPLAY 1
#define JGR_VIEW_CAPTURE 1
#define JGR_FPS_LOGGING 1
#define JGR_TEST_GE_SUBMIT 1
#define JGR_TEST_GE_COMMANDS 1
#define JGR_GE_SUBMIT_H
#include "gpu_replay.h"
#include "ge_list.h"
static unsigned storage[8192],expected[8192],*reference,observed,publishes;
static JgrGuList list;
JgrGuList *gu_list=&list;
static void word(unsigned op,unsigned arg){*reference++=(op<<24)|(arg&0xffffffu);}
static void ref_draw(int p,int f,int n,const void *i,const void *v)
{
    if(f)word(0x12,f);
    if(i){word(0x10,((uintptr_t)i>>8)&0xf0000);word(2,(uintptr_t)i);}
    if(v){word(0x10,((uintptr_t)v>>8)&0xf0000);word(1,(uintptr_t)v);}
    word(4,((unsigned)p<<16)|(unsigned)n);
}
static void ref_call(const void *p)
{word(0x10,((uintptr_t)p>>8)&0xf0000);word(0x0a,(uintptr_t)p);}
void gfx_replay_draw(unsigned k,unsigned p,unsigned f,unsigned n,const void *i,const void *v)
{(void)k;(void)p;(void)f;(void)n;(void)i;(void)v;observed++;}
void __real_sceGuDrawArray(int p,int f,int n,const void *i,const void *v)
{unsigned *save=reference;reference=gu_list->current;ref_draw(p,f,n,i,v);gu_list->current=reference;reference=save;publishes++;}
int __real_sceGuCallList(const void *p)
{unsigned *save=reference;reference=gu_list->current;ref_call(p);gu_list->current=reference;reference=save;publishes++;return 0;}
void ge_submit_draw(int,int,int,const void *,const void *);
#define sceGuDrawArray __wrap_sceGuDrawArray
#define sceGuCallList __wrap_sceGuCallList
#include "../src/ge_submit.c"
int main(void)
{
    unsigned total=0;
    for(unsigned round=0;round<12;round++) {
        list=(JgrGuList){storage,storage,0};reference=expected;ge_submit_reset();
        unsigned prior=publishes,seen=observed,n=round*13+31;
        for(unsigned j=0;j<n;j++) {
            if(j%5==0) {const void *v=(void *)(uintptr_t)(0x48000100u+j*64);ge_submit_call(v);ref_call(v);}
            else {
                int format=j%3 ? 0x0080819f:0,primitive=j%7,count=j*3;
                const void *i=j%2 ? (void *)(uintptr_t)(0x08810000u+j*32):NULL;
                const void *v=j%4 ? (void *)(uintptr_t)(0x44000100u+j*16):NULL;
                ge_submit_draw(primitive,format,count,i,v);ref_draw(primitive,format,count,i,v);
            }
            assert(list.current-storage==reference-expected);
            assert(!memcmp(storage,expected,(reference-expected)*sizeof *storage));
            assert(publishes-prior==(j+1)/32 && observed-seen==j+1 && !replay_nested);
        }
        total+=n;
    }
    for(unsigned round=0;round<32;round++) {
        list=(JgrGuList){storage,storage,0};reference=expected;ge_submit_reset();
        unsigned prior=publishes,seen=observed,weight=0;
        for(unsigned j=0;j<100;j++) {
            unsigned batches=1+(j*17+round)%32;
            const void *p=(void *)(uintptr_t)(0x08810000u+j*128);
            ge_submit_city_chain(p,batches);ref_call(p);weight+=batches;
            assert(publishes-prior==weight/32 && observed-seen==j+1 && !replay_nested);
            assert(list.current-storage==reference-expected);
            assert(!memcmp(storage,expected,(reference-expected)*sizeof *storage));
        }
    }
    printf("GE command checks passed: %u mixed submissions, identical words and 32-draw kicks\n",total);
}
