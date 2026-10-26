/* Real replay backend and controller against a deterministic GE queue. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#define JGR_GPU_REPLAY 1
#define JGR_VIEW_CAPTURE 1
#define JGR_DIAGNOSTICS 1
#define JGR_FPS_LOGGING 1
#include "spike_capture.h"
#include "ge_list.h"
#define BUF_WIDTH 512
#define GFX_COLOR_BYTES 2u
typedef struct {unsigned words[512];} PspGeContext;
static unsigned dlist[16384],list_capacity=sizeof dlist,frame_logic_us=11000;
static JgrGuList list;
JgrGuList *gu_list=&list;
static unsigned char colour[BUF_WIDTH*SCR_H*GFX_COLOR_BYTES];
#define JGR_REPLAY_TEST_COLOUR colour
static unsigned now,ge_state,active,queues,drains,heartbeats,io_calls;
static unsigned fail_queue,fail_sync,fail_context,fail_image,fail_alloc,cancel_at,save_calls,alloc_calls;
static unsigned order[4096],order_count;
enum {HANG_GE_WAIT,HANG_DIAGNOSTIC};
static void hang_mark(unsigned phase){assert(phase<=HANG_DIAGNOSTIC);heartbeats++;}
static unsigned sceGuCheckList(void){return (unsigned)((char *)list.current-(char *)list.start);}
static unsigned sceKernelGetSystemTimeLow(void){return now;}
static void sceKernelDelayThread(unsigned us){now+=us;}
static void sceKernelDcacheWritebackRange(void *p,unsigned n){(void)p;assert(!active && n==128);}
static int sceGeSaveContext(PspGeContext *c){assert(!active);save_calls++;c->words[0]=ge_state;return 0;}
static int sceGeRestoreContext(const PspGeContext *c)
{assert(!active);if(fail_context){fail_context=0;return -1;}ge_state=c->words[0];return 0;}
static void pixels(unsigned value){memset(colour,(unsigned char)value,sizeof colour);}
static unsigned execute_commands(void)
{
    unsigned draws=0;
    for(unsigned *p=dlist;p<list.current;p++) {
        unsigned op=*p>>24;
        if(op==0x0c)break;
        if(op==0x01){ge_state=0;pixels(0);}
        if(op==0x02){ge_state+=*p&255;draws++;pixels(ge_state);}
    }
    return draws;
}
static int sceGeListEnQueue(const void *p,void *stall,int cb,void *args)
{
    assert(!active && p==dlist && !stall && cb==-1 && !args && !io_calls);
    queues++;if(fail_queue==queues)return -1;active=1;return (int)queues;
}
static int sceGeListSync(int id,int mode)
{
    assert(id==(int)queues && !mode && active);
    unsigned draws=execute_commands();now+=100+draws*100;
    order[order_count++]=draws;assert(order_count<4096);
    if(fail_image==queues)colour[0]^=1;
    if(fail_sync==queues)return -1; /* still active until recovery fence */
    active=0;return 0;
}
static int sceGeListDeQueue(int id){assert(id==(int)queues);return 0;}
static int sceGeDrawSync(int mode){assert(!mode);active=0;drains++;return 0;}
static void *test_alloc(size_t bytes){return ++alloc_calls==fail_alloc ? NULL:malloc(bytes);}
#define malloc test_alloc
#include "../src/gfx_replay.inc"
#undef malloc

typedef struct {int available;unsigned stops;} MeProfile;
typedef struct {int enabled;unsigned timeouts,fallbacks,quarantined;} AudioMeProfile;
static void me_profile_snapshot(MeProfile *out){*out=(MeProfile){1,0};}
static void audio_me_profile_read(AudioMeProfile *out){*out=(AudioMeProfile){1,0,0,0};}
typedef struct {SpikeFrame frame;GfxFrameSample timing;unsigned tick;float forward[3];
    MeProfile me;AudioMeProfile audio;} SpikeDetail;
typedef struct {void *h,*base;} TestStage;
typedef struct {struct {unsigned logic_tick;} pl;TestStage st;int loaded;} Level;
typedef struct stat SceIoStat;
typedef struct {unsigned Buttons;} SceCtrlData;
enum {PSP_CTRL_START=8,PSP_CTRL_HOME=0x10000};
static int running=1,power_sleeping,power_resumed,paused,shot_fail,stat_override;
static unsigned physical_buttons,resumes,spike_generation=17;
static SpikeCapture spike_capture;
static SpikeDetail spike_pending;
static char spike_text_buffer[4096];
static int sceCtrlPeekBufferPositive(SceCtrlData *pad,int count)
{assert(count==1);pad->Buttons=physical_buttons;return 1;}
static void audio_pause_music(int on){paused=on;io_calls++;}
static void npcs_view_finish(void){assert(paused);}
static void traffic_me_service(void){assert(paused);}
static int sceIoGetstat(const char *p,SceIoStat *s){assert(paused);return stat_override ? 0:stat(p,s);}
static int render_bench_dump(const char *p){(void)p;assert(paused);return shot_fail ? -1:512*272*4;}
static const char *crash_build_id(void){return "host_replay_fixture";}
static int scePowerGetCpuClockFrequencyInt(void){return 333;}
static int scePowerGetBusClockFrequencyInt(void){return 166;}
static int sceIoSync(const char *path,int mode){(void)path;assert(paused && !mode);return 0;}
static void runtime_log(const char *fmt,...){(void)fmt;assert(paused);}
static void runtime_log_flush(void){assert(paused);}
void gfx_note_resume(unsigned time){assert(!paused && time==now);resumes++;}
static void stage_dump_frame(const TestStage *s,FILE *out){(void)s;(void)out;assert(paused);}
#include "../src/gpu_replay_runtime.inc"
static int cancel(void){return cancel_at && queues>=cancel_at;}
static void reset(void)
{
    gfx_replay_arm();list=(JgrGuList){dlist,dlist,0};ge_state=0;pixels(0);
    queues=drains=heartbeats=io_calls=order_count=save_calls=alloc_calls=0;
    fail_queue=fail_sync=fail_context=fail_image=fail_alloc=cancel_at=0;
    gfx_replay_cancel_hook(cancel);
}
static void record(void)
{
    replay_begin_context();replay_begin_list();*list.current++=0x01000000;
    gfx_replay_scope(GFX_STAGE,0);
    for(unsigned i=0;i<130;i++) {
        if(i==100)gfx_replay_scope(GFX_EFFECTS,GPU_FOCUS_WORLD_TAGS);
        gfx_replay_material(i<100 ? 1:2,(void *)(uintptr_t)0x1234,i,i/4,7);
        gfx_replay_draw(1,3,1,3,NULL,(void *)(uintptr_t)(0x8000+i*16));
        *list.current++=0x02000001;
    }
    replay_finish_list();*list.current++=0x0f000001;*list.current++=0x0c000000;
    replay_submitted(sceGuCheckList());execute_commands();
}
static GfxFrameSample normal(void)
{return (GfxFrameSample){.serial=33,.present_us=50000,.logic_us=10000,.submit_us=10000,.overlap_logic_us=20000,
    .vblank_us=10000,.gpu_list_begin_us=10000,.gpu_tail_us=20000,.gpu_finish_us=38000,.gpu_finish_seen=1,.gpu_fence_begin_us=40000};}
static void finish(void){GfxFrameSample n=normal();replay_after_fence(&n,0);}
static SpikeDetail detail(unsigned frame)
{
    SpikeDetail d={.frame={.frame=frame,.generation=17,.stage=1,.zone=2,.player_ticks=1},
        .timing=normal(),.tick=frame,.forward={0,0,1},.me={1,0},.audio={1,0,0,0}};return d;
}
static void feed(Level *l,SpikeDetail *d)
{
    io_calls=0;replay_live_count=replay_live_next=replay_requested=0;
    memset(&replay,0,sizeof replay);replay_button();
    for(unsigned i=0;i<32;i++) {
        *d=detail(i);l->pl.logic_tick=i+1;assert(!replay_control(l,d,1));
        assert(gfx_replay_busy()==(i==31));assert(!io_calls);
    }
}
int main(void)
{
    reset();record();unsigned original[16384];memcpy(original,dlist,sizeof dlist);finish();
    assert(replay.ready && !replay.error && replay.draws==130 && replay.points==4);
    assert(!memcmp(dlist,original,sizeof dlist) && ge_state==130 && colour[0]==130);
    assert(replay.image_checks==42 && !replay.image_mismatches && !io_calls);
    assert(replay.commands_before==replay.commands_after && replay.original_hash==replay.final_hash);
    const unsigned costs[]={0,64,100,130};
    for(unsigned i=0;i<4;i++)for(unsigned j=0;j<8;j++) {
        assert(replay.point[i].count==8 && replay.point[i].us[j]==100+costs[i]*100);
        assert(replay.point[i].prime_us[j]==13100);
    }
    /* Full prime then prefix: forward and reverse schedules really execute. */
    for(unsigned r=0;r<2;r++)for(unsigned p=0;p<4;p++)for(unsigned s=0;s<5;s++)
        assert(order[2+(r*4+p)*10+s*2]==costs[r ? 3-p:p]);
    assert(replay.draw[100].material==2 && replay.draw[100].batch==100 && replay.draw[99].material==1);
    for(unsigned fault=REPLAY_CONTEXT;fault<=REPLAY_CANCEL;fault++) {
        reset();record();
        if(fault==REPLAY_CONTEXT)fail_context=1;
        if(fault==REPLAY_ALLOC)fail_alloc=8; /* partial allocation cleanup */
        if(fault==REPLAY_QUEUE)fail_queue=3;
        if(fault==REPLAY_SYNC)fail_sync=3;
        if(fault==REPLAY_IMAGE)fail_image=2; /* corrupt a full-frame prime */
        if(fault==REPLAY_CANCEL)cancel_at=3;
        finish();assert(replay.ready && replay.error==fault && !active && colour[0]==130 && ge_state==130);
        assert(!memcmp(dlist,original,sizeof dlist));
        if(fault==REPLAY_SYNC)assert(drains==1);
    }
    reset();record();replay.draws=GPU_REPLAY_DRAWS;gfx_replay_draw(1,3,0,3,NULL,NULL);finish();
    assert(replay.error==REPLAY_OVERFLOW && !queues && colour[0]==130);
    Level l={.loaded=1,.st={(void *)1,(void *)0x1234}};SpikeDetail d;
    for(unsigned trial=0;trial<5;trial++) {
        reset();feed(&l,&d);record();finish();d=detail(32);l.pl.logic_tick=33;
        if(trial==1)d.frame.eye[0]=10; /* arm-to-captured-frame movement */
        if(trial==2)shot_fail=1;
        if(trial==3)stat_override=1; /* no free filename: no accidental overwrite */
        assert(replay_control(&l,&d,1)==2 && !replay.ready && !replay_live_count && !paused);
        assert(replay_last_ok==(trial==0 || trial==4));shot_fail=stat_override=0;
    }
    assert(resumes==5);
    reset();feed(&l,&d);physical_buttons=PSP_CTRL_START;record();finish();
    assert(replay.error==REPLAY_CANCEL);physical_buttons=0;gfx_replay_ack();
    reset();feed(&l,&d);memset(&replay,0,sizeof replay);d.frame.generation++;
    assert(!replay_live_still(&d));d=detail(1);d.forward[2]=-1;assert(!replay_live_still(&d));
    assert(!replay_control(&l,&d,0) && !replay_live_count);
    puts("GPU replay checks passed: exact list/image/context, both orders, fault fences, cancellation, stationary baseline, writer recovery");
}
