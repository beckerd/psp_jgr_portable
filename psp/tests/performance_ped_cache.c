/* Separate CPU-cache/RAM copies exercise actual transport publication ranges.
   Worker scratch may stay stale on the CPU; reset replay must reclaim it. */
#define JGR_TEST_PED_TRANSPORT 1
#define CHAR_GE_SKINNING 1
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
static void sceKernelDcacheWritebackAll(void){}
static void sceKernelDcacheWritebackRange(const void *p,unsigned n){(void)p;(void)n;}
static void sceKernelDcacheWritebackInvalidateRange(void *,unsigned);
static void sceKernelDcacheInvalidateRange(void *,unsigned);
static void sceKernelDelayThread(unsigned);
#include "../src/charanim.c"
static void sceGuDrawArray(int p,int f,int n,const void *i,const void *v)
{(void)p;(void)f;(void)n;(void)i;(void)v;assert(0);}
static PedMeJob ram;
static unsigned published,invalidated,delays,fail_fence;
static int fail_queue,cancelled;
static void sceKernelDcacheWritebackInvalidateRange(void *p,unsigned n)
{assert(p==&ped_me_job && !(n&63));published=n;memcpy(&ram,p,n);}
static void sceKernelDcacheInvalidateRange(void *p,unsigned n)
{assert(p==&ped_me_job && !(n&63));invalidated=n;memcpy(p,&ram,n);}
static void sceKernelDelayThread(unsigned n){assert(n==1000);delays++;fail_fence=0;}
unsigned me_queue_begin(int (*fn)(int),int arg)
{(void)fn;(void)arg;return fail_queue ? 0:17;}
int me_queue_wait(unsigned ticket,unsigned *a,unsigned *b,unsigned *c)
{
    assert(ticket==17);*a=*b=*c=0;if(fail_fence)return -1;
    if(cancelled) {for(unsigned i=0;i<(unsigned)cancelled;i++)if(ped_render_step(&ram))break;return 0;}
    while(!ped_render_step(&ram)){}return 1;
}
int main(void)
{
    struct {PedNativePlan p;PedNativeRun run;PedNativePoint point;PedNativeAttribute attr;} blob={0};
    blob.p=(PedNativePlan){.nbones=1,.nruns=1,.npositions=1,.nvertices=1,
        .runs=offsetof(typeof(blob),run),.positions=offsetof(typeof(blob),point),.attributes=offsetof(typeof(blob),attr)};
    blob.run=(PedNativeRun){0,0,1,0};blob.point=(PedNativePoint){1,2,3,0};blob.attr.color=0xff123456;
    JgcBone bone={.parent=-1,.pos={3,5,7},.scl={1,1,1}};JgcChar model={.nbones=1};
    Chars bank={.chars=&model,.bones=&bone};unsigned outputs[32][6],commands[32][5],want[32][6],want_commands[32][5];
    unsigned cases=0,fulls=0,partials=0;chars_ped_me_mode(1);
    for(unsigned n=1;n<=32;n++)for(unsigned fault=0;fault<5;fault++) {
        ped_me_drain();ped_me_count=n;
        fail_queue=fault==1;cancelled=fault==2?3:fault==3?7:0;fail_fence=fault==4;
        int was_clean=ped_me_scratch_clean;
        for(unsigned i=0;i<n;i++)ped_me_job.entry[i]=(PedMeEntry){.bank=&bank,.plan=(void *)&blob,
            .out=(void *)outputs[i],.commands=commands[i],.model=0,.motion=-1,.opacity=1,.x=i*2.f,.yaw=i*.13f};
        PedMeJob reference=ped_me_job;reference.count=n;reference.next=reference.phase=0;
        for(unsigned i=0;i<n;i++){reference.entry[i].out=(void *)want[i];reference.entry[i].commands=want_commands[i];}
        while(!ped_render_step(&reference)){}
        chars_ped_me_kick();
        assert(published==(was_clean ? ped_render_job_header_bytes(n):sizeof ped_me_job));
        if(was_clean)partials++;else fulls++;
        if(ped_me_pending){if(!ped_me_join())ped_me_replay();assert(invalidated==ped_render_job_header_bytes(n));}
        assert(!ped_me_pending && ped_me_scratch_clean==!(fail_queue || cancelled));
        assert(!memcmp(outputs,want,n*sizeof *outputs) && !memcmp(commands,want_commands,n*sizeof *commands));cases++;
    }
    assert(fulls && partials && delays==32);
    printf("pedestrian cache checks passed: %u batches, %u full/%u partial publications, reset/replay/fence retry; exact vertices and commands\n",cases,fulls,partials);
}
