/* The scheduler is driven one chunk at a time. Inputs may be released or
   cancelled at any boundary, including immediately after submission. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define sceKernelDcacheWritebackRange(a,b) ((void)(a),(void)(b))
#define sceKernelDcacheInvalidateRange(a,b) ((void)(a),(void)(b))
#define sceKernelDcacheWritebackInvalidateRange(a,b) ((void)(a),(void)(b))
#include "../src/shadow_frame.c"

static int available=1,status,cancelled;
static unsigned sequence;
int me_shadow_available(void){return available;}
unsigned me_shadow_begin_published(int (*step)(int),int arg)
{
    assert(!ticket && step==shadow_frame_step && arg==(int)(uintptr_t)frame);
    cancelled=0;status=-1;return ++sequence;
}
int me_shadow_poll(unsigned id){assert(id==sequence);return status;}
void me_shadow_cancel(unsigned id){assert(id==sequence);cancelled=1;}
static float view[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
static float projection[16]={1,0,0,0,0,1,0,0,0,0,-11.f/9.f,-20.f/9.f,0,0,-1,0};
static float planes[6][4];
static void submit_city(LevelShadow *s)
{
    ShadowFrameInput *in=shadow_frame_acquire(s,view,projection,planes);
    assert(in);in->visibility.sectors=1;
    shadow_frame_submit(in);
    assert(expected && ticket);
}
int main(int argc,char **argv)
{
    assert(argc==3);
    LevelShadow s;assert(level_shadow_load(&s,argv[1],argv[2],1)==0);
    shadow_frame_publish_assets(&s);
    available=0;assert(!shadow_frame_acquire(&s,view,projection,planes));available=1;
    submit_city(&s);
    /* A normal late frame never calls its chunk or waits for acknowledgement. */
    assert(!prepare_chunk(frame));assert(!shadow_frame_result() && cancelled);
    assert(!shadow_frame_acquire(&s,view,projection,planes));
    status=0;shadow_frame_tick();
    submit_city(&s);
    unsigned steps=0;
    do {assert(++steps<1000);}while(!prepare_chunk(frame));
    status=1;
    const ShadowFramePackets *out=shadow_frame_result();
    assert(out && out->count==1 && out->city_meshes==1 && out->ni==36 && out->nv==8);
    assert(!shadow_frame_result());
    submit_city(&s);assert(!prepare_chunk(frame));
    /* The old result can finish after a transition. Asset reads remain
       valid until retirement, even when the Level address is reused. */
    shadow_frame_release(&s);assert(!s.city && retired.city && !owner && cancelled);
    while(!prepare_chunk(frame)){}
    status=1;shadow_frame_tick();assert(!retired.city && !frame && !ticket);
    assert(level_shadow_load(&s,argv[1],argv[2],1)==0);
    submit_city(&s);shadow_frame_trim(&s);assert(cancelled && s.city && frame);
    status=0;shadow_frame_tick();assert(!frame && s.city && !trimming);
    submit_city(&s);shadow_frame_tick();assert(cancelled && !shadow_frame_result());
    status=0;shadow_frame_tick();
    submit_city(&s);
    frame->out.overflow=1;status=1;
    assert(!shadow_frame_result());
    shadow_frame_release(&s);assert(!frame && !s.city);
    ShadowFrameStats counts;shadow_frame_stats(&counts);
    assert(counts.ready==1 && counts.late==1 && counts.overflow==1 && counts.unavailable==1);
    puts("shadow frame deadline, publication, overflow and unload checks passed");
}
