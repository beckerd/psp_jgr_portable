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
static ShadowFrameScene scene={.city={.sectors=1},.scene=-1,.actor_mask=1};
static ShadowFrameDisplay display;
static int offer(LevelShadow *s)
{
    ShadowFrameInput *in=shadow_frame_acquire(s,view,projection,planes,&scene);
    if(!in)return 0;
    shadow_frame_submit(in);
    assert(ticket);
    return 1;
}
static void finish(void)
{
    unsigned steps=0;
    do {assert(++steps<1000);}while(!prepare_chunk(frame));
    status=1;
}
int main(int argc,char **argv)
{
    assert(argc==3);
    assert(SHADOW_REFRESH_FRAMES==2 && SHADOW_JOB_TIMEOUT_FRAMES==10 && SHADOW_MAX_AGE==20);
    LevelShadow s;assert(level_shadow_load(&s,argv[1],argv[2],1)==0);
    shadow_frame_publish_assets(&s);
    clock_frame=UINT32_MAX-7;
    available=0;assert(!offer(&s));available=1;

    /* The first request misses its own frame, then finishes on frame 1.
       Neither missing the deadline nor the start of another frame cancels it. */
    assert(offer(&s));unsigned first=ticket;
    assert(!prepare_chunk(frame));assert(!shadow_frame_result(&display) && !cancelled);
    shadow_frame_tick();scene.caster[0].position[0]=12.f;view[3]=-12.f;
    assert(!offer(&s) && ticket==first && !cancelled);
    finish();assert(shadow_frame_result(&display));
    assert(display.actor_delta[0][0]==12.f && display.source_view[3]==0);
    assert(display.packets.count==1 && display.packets.city_meshes==1 &&
           display.packets.ni==36 && display.packets.nv==8);
    float original=display.packets.vertices[0][0];
    /* At frame two the replacement takes the worker buffer. The renderer
       keeps the first pose in the compact copy throughout missed refreshes. */
    shadow_frame_tick();assert(offer(&s) && ticket!=first);unsigned second=ticket;
    assert(!prepare_chunk(frame));
    assert(shadow_frame_result(&display) && !cancelled);
    assert(display.packets.vertices!=frame->out.vertices && display.packets.vertices[0][0]==original);
    for(unsigned age=SHADOW_REFRESH_FRAMES+1;age<=SHADOW_MAX_AGE;age++) {
        shadow_frame_tick();scene.caster[0].position[0]+=4.f;view[3]-=4.f;
        assert(!offer(&s) && ticket==second);
        assert(cancelled==(age-SHADOW_REFRESH_FRAMES>SHADOW_JOB_TIMEOUT_FRAMES));
        assert(shadow_frame_result(&display));
        assert(display.actor_delta[0][0]==scene.caster[0].position[0] && display.source_view[3]==0);
    }
    shadow_frame_tick();assert(cancelled && !offer(&s) && ticket==second);
    assert(!shadow_frame_result(&display)); /* Only source age 21 expires the old pose. */
    status=0;shadow_frame_tick();view[3]=0.f;assert(offer(&s));finish();assert(shadow_frame_result(&display));

    /* A reused actor slot is masked independently; static city geometry
       keeps drawing across roster changes without scheduling another job. */
    shadow_frame_tick();scene.caster[0].event++;
    assert(!offer(&s) && shadow_frame_result(&display));
    assert((display.caster_mask&3u)==1u);
    shadow_frame_tick();view[3]+=1000.f;assert(offer(&s));assert(!shadow_frame_result(&display));
    finish();
    shadow_frame_tick();view[3]=0;assert(offer(&s));assert(!shadow_frame_result(&display));
    finish();assert(shadow_frame_result(&display));
    shadow_frame_tick();projection[11]+=.1f;assert(offer(&s));assert(!shadow_frame_result(&display));
    shadow_frame_release(&s);assert(!s.city && retired.city && !owner && cancelled);
    finish();shadow_frame_tick();assert(!retired.city && !frame && !ticket && !storage);
    assert(level_shadow_load(&s,argv[1],argv[2],1)==0);
    assert(offer(&s));shadow_frame_trim(&s);assert(cancelled && s.city && frame);
    status=0;shadow_frame_tick();assert(!frame && s.city && !trimming);
    assert(offer(&s));frame->out.overflow=1;status=1;assert(!shadow_frame_result(&display));
    /* Skipping a render invalidates the last pose. A previously completed
       empty output is authoritative, even if a nonempty one was held. */
    shadow_frame_tick();shadow_frame_tick();assert(offer(&s));finish();assert(shadow_frame_result(&display));
    /* Force the compact allocation to fail; the old mesh must survive a
       full real worker run in the free prefixes of the same allocation. */
    failed_capacity=1;
    for(unsigned n=1;n<=SHADOW_REFRESH_FRAMES;n++) {
        shadow_frame_tick();assert(offer(&s)==(n==SHADOW_REFRESH_FRAMES));
    }
    assert(front_location==FRONT_TAIL && shadow_frame_result(&display));
    float retained=display.packets.vertices[0][0];finish();
    assert(display.packets.vertices[0][0]==retained && (uintptr_t)display.packets.vertices%64u==0);
    frame->out=(ShadowFramePackets){0};status=1;assert(!shadow_frame_result(&display));
    shadow_frame_release(&s);assert(!frame && !s.city && !storage);
    ShadowFrameStats counts;shadow_frame_stats(&counts);
    assert(counts.late>=2 && counts.overflow==1 && counts.unavailable==1 && counts.max_age==SHADOW_MAX_AGE);
    assert(counts.held>=19 && counts.cancelled>=3 && counts.expired==1);
    /* A four-frame ME delay spans two request periods. A completed job
       can retire and lend its slot to the latest pose on the same frame. */
    assert(level_shadow_load(&s,argv[1],argv[2],1)==0);
    assert(offer(&s));finish();assert(shadow_frame_result(&display));
    shadow_frame_tick();assert(!offer(&s));assert(shadow_frame_result(&display));
    shadow_frame_tick();assert(offer(&s));unsigned delayed=ticket;
    assert(shadow_frame_result(&display));
    for(unsigned i=1;i<4;i++) {
        shadow_frame_tick();assert(!offer(&s) && ticket==delayed && !cancelled);
        assert(shadow_frame_result(&display));
    }
    shadow_frame_tick();finish();assert(offer(&s) && ticket!=delayed);
    assert(shadow_frame_result(&display) && shown.stamp==clock_frame-4);
    finish();assert(shadow_frame_result(&display));shadow_frame_release(&s);
    shadow_frame_stats(&counts);
    assert(counts.ready==3 && counts.ready_by_refresh==2 && counts.max_ready_age==4);

    /* Every job in this run finishes by the next refresh. Drive completions
       at the start of that display frame so a due request can reuse the slot. */
    assert(level_shadow_load(&s,argv[1],argv[2],1)==0);
    unsigned submissions=0,visible=0;
    const unsigned delays[]={1,0,2,1};
    clock_frame=UINT32_MAX-23;
    for(unsigned i=0;i<600;i++) {
        shadow_frame_tick();
        if(ticket && clock_frame-pending.stamp==delays[(submissions-1)%4])finish();
        int submitted=offer(&s);
        assert(submitted==(i%SHADOW_REFRESH_FRAMES==0));
        if(submitted) {
            if(!delays[submissions%4])finish();
            submissions++;
        }
        int shown_now=shadow_frame_result(&display);
        assert(shown_now==(i!=0));visible+=(unsigned)shown_now;
    }
    assert(submissions==300 && visible==599);
    shadow_frame_stats(&counts);
    assert(counts.ready==submissions && counts.ready_by_refresh==submissions && counts.max_ready_age==2);
    shadow_frame_release(&s);
    printf("shadow frames: %u refreshes; %u/600 visible, initial job late; ownership and cuts passed\n",submissions,visible);
}
