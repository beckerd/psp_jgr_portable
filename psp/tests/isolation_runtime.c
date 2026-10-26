/* Exercise the real collector/writer with a fake completed-frame stream.
   Platform I/O is counted so no capture write can creep into measurement. */
#include <assert.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <sys/stat.h>
#define JGR_RENDER_ISOLATION 1
#define JGR_VIEW_CAPTURE 1
#define JGR_DIAGNOSTICS 1
#define JGR_FPS_LOGGING 1
#include "spike_capture.h"
#include "city_profile.h"
#include "rival_probe.h"
#include "traffic_draw_profile.h"
typedef struct {SpikeFrame frame;GfxFrameSample timing;unsigned tick,buttons,overlap_buttons,latest_buttons;
    float forward[3];unsigned actor_me[8];int npcs,vehicles;
    struct {unsigned actors;} native_peds;
    struct {int available;unsigned stops;} me;
    struct {int enabled;unsigned timeouts,fallbacks,quarantined;} audio;
#if JGR_RIVAL_TEST
    RivalProbeFrame rivals;
#endif
#if JGR_TRAFFIC_TEST
    TrafficDrawProbe traffic_probe;TrafficDrawProfile traffic_draw;
#endif
    struct {CityTiming timing;unsigned calibration_steps,calibration_us;} city;
} SpikeDetail;
typedef struct {void *h;} TestStage;
typedef struct {struct {unsigned logic_tick;} pl;TestStage st;int loaded;} Level;
typedef struct stat SceIoStat;
static SpikeCapture spike_capture;
static SpikeDetail spike_pending;
static unsigned spike_generation=17,io_calls,resumes,mask,enabled,paused,shot_fail;
static char spike_text_buffer[4096];
enum {HANG_DIAGNOSTIC=1};
static void audio_pause_music(int on){paused=(unsigned)on;io_calls++;}
static void hang_mark(unsigned p){assert(p==HANG_DIAGNOSTIC);}
static void npcs_view_finish(void){assert(paused);io_calls++;}
static void traffic_me_service(void){assert(paused);io_calls++;}
static int sceIoGetstat(const char *path,SceIoStat *s){assert(paused);io_calls++;return stat(path,s);}
static int render_bench_dump(const char *path){(void)path;assert(paused);io_calls++;return shot_fail ? -1:512*272*4;}
static const char *crash_build_id(void){return "host_runtime_fixture";}
static int scePowerGetCpuClockFrequencyInt(void){return 333;}
static int scePowerGetBusClockFrequencyInt(void){return 166;}
static int sceIoSync(const char *path,int mode){(void)path;assert(!mode && paused);io_calls++;return 0;}
static void runtime_log(const char *fmt,...){(void)fmt;assert(paused);io_calls++;}
static void runtime_log_flush(void){assert(paused);io_calls++;}
static unsigned sceKernelGetSystemTimeLow(void){return 99;}
void gfx_note_resume(unsigned now){assert(!paused && now==99);resumes++;}
static void stage_city_profile_mode(int on){assert(!on);}
#if JGR_CITY_HYPOTHESES
static unsigned profile_mode;
static void stage_city_profile_select(unsigned mode){profile_mode=mode;}
#endif
static void chars_actor_timing_mode(int on){assert(!on);}
void gfx_raster_probe(int on,unsigned value){enabled=on;mask=value;}
#if JGR_TRAFFIC_TEST
static unsigned traffic_selected;
void traffic_draw_probe_select(unsigned mode){traffic_selected=mode;}
#endif
#if JGR_CITY_SUBMISSION
#include "render_isolation.h"
#include "city_submission.h"
static CitySubmissionSample submit_sample;
static unsigned submit_active;
static void stage_city_submit_select(const TestStage *s,unsigned mode)
{
    submit_active=s!=NULL;
    submit_sample=(CitySubmissionSample){.mode=mode,.valid=!!s,.entries=10,.objects=5,
        .batches=mode==ISO_CITY_BYPASS ? 0:10,.triangles=mode==ISO_CITY_BYPASS ? 0:30,.signature=123};
#if JGR_GPU_FOCUS
    submit_sample.texture_eligible=mode==ISO_CITY_NATIVE ? 0:6;
    submit_sample.texture_triangles=mode==ISO_CITY_NATIVE ? 0:18;
    submit_sample.texture_disabled=mode==ISO_CITY_TEXTURE ? 6:0;
#endif
}
static void stage_city_submit_sample(CitySubmissionSample *out){*out=submit_sample;
#if JGR_CITY_HYPOTHESES
    for(unsigned i=0;i<CITY_HYP_WORK_COUNT;i++)out->work[i]=i+1;
#endif
}
#endif
#if JGR_CITY_HUNT || JGR_CITY_SUBMISSION
static void stage_dump_frame(const TestStage *s,FILE *out){(void)s;(void)out;assert(paused);}
#endif
#if JGR_CITY_HUNT || JGR_CITY_SUBMISSION || JGR_TRAFFIC_TEST
void gfx_raster_tag(unsigned tag){mask=tag;}
#endif
#if JGR_CITY_HUNT
#include "city_hunt.h"
static unsigned selected_kind,selected_material,selected_low,selected_high;
static void stage_city_hunt_begin(const TestStage *s){assert(s->h);}
static void stage_city_hunt_end(void){selected_kind=0;}
static void stage_city_hunt_select(unsigned kind,unsigned material,unsigned low,unsigned high)
{selected_kind=kind;selected_material=material;selected_low=low;selected_high=high;}
static unsigned stage_city_hunt_partition(unsigned kind,unsigned material,unsigned low,unsigned high,unsigned *cut)
{
    unsigned keys[128],count=0;
    for(unsigned i=0;i<128;i++)if(city_hunt_matches(kind,material,low,high,i,i/4)) {
        unsigned key=kind==HUNT_MATERIAL ? i/4:i;if(!count || keys[count-1]!=key)keys[count++]=key;
    }
    if(count)*cut=keys[count==1 ? 0:count/2-1];return count;
}
static void stage_city_hunt_frame(unsigned out[4])
{
    memset(out,0,16);out[2]=128;
    for(unsigned i=0;i<128;i++)if(city_hunt_matches(selected_kind,selected_material,selected_low,selected_high,i,i/4)){out[0]++;out[1]+=3;}
}
static void stage_city_hunt_dump(const TestStage *s,FILE *out)
{
    assert(s->h && paused);fputs("CITY_INVENTORY ready=1 overflow=0 mip_textures=0 mip_bytes=0 pinned_textures=0 pinned_bytes=0\n",out);
    for(unsigned i=0;i<128;i++) {
        fprintf(out,"CITY_BATCH id=%u material=%u texture=%u pass=0 flags=0 indices=3 vertices=3 width=64 height=64 texture_flags=0 pinned=0 mip_slot=0\n",i,i/4,i/4);
        fprintf(out,"CITY_OWNER batch=%u object=%u flags=0 center=0,0,0 radius=1\n",i,i);
    }
}
#endif
static void words(FILE *out,const char *names,const void *data,unsigned bytes)
{
    unsigned i=0;const char *p=names;
    while(*p){const char *end=strchr(p,' ');size_t len=end ? (size_t)(end-p):strlen(p);unsigned value;
        assert(i+sizeof value<=bytes);memcpy(&value,(const char *)data+i,sizeof value);i+=sizeof value;
        fprintf(out," %.*s=%u",(int)len,p,value);p=end ? end+1:p+len;}
    assert(i==bytes);fputc('\n',out);
}
#define SPIKE_WORDS(out,tag,names,value) words(out,names,&(value),sizeof(value))
#include "../src/isolation_runtime.inc"
static SpikeDetail detail(unsigned frame)
{
    SpikeDetail d={0};d.frame.frame=frame;d.frame.player_ticks=1;
    d.frame.cpu_us[FPS_CPU_LOGIC+LOGIC_PLAYER]=6000;
    d.frame.player_us[FPS_PLAYER_TRAFFIC]=1000;d.frame.player_us[FPS_PLAYER_VEHICLE_CONTACTS]=300;
    d.frame.stage=1;d.frame.zone=2;d.frame.stage_tris=5000;d.frame.stage_draws=158;
    d.forward[2]=1;d.tick=frame;d.npcs=62;d.vehicles=11;d.native_peds.actors=8;
    d.me.available=d.audio.enabled=1;
    d.timing=(GfxFrameSample){.probe_token=frame+1,.probe_mask=mask,.present_us=50000,
        .logic_us=10000,.submit_us=19000,.overlap_logic_us=10000,.ge_us=300,.vblank_us=12000,
        .gpu_list_begin_us=frame*50000,.gpu_tail_us=frame*50000+19000,
        .gpu_finish_us=frame*50000+24000,.gpu_finish_seen=1,.gpu_fence_begin_us=frame*50000+30000};
#if JGR_CITY_HUNT
    unsigned saving=0;
    if(city_hunt_matches(selected_kind,selected_material,selected_low,selected_high,18,4))saving+=6000;
    if(city_hunt_matches(selected_kind,selected_material,selected_low,selected_high,88,22))saving+=2000;
    d.timing.gpu_finish_us=frame*50000+40000-saving;d.timing.vblank_us=9000+saving;
#endif
#if JGR_CITY_SUBMISSION
    unsigned saving=submit_sample.mode==ISO_CITY_BYPASS ? 11000:submit_sample.mode==ISO_CITY ? 6000:0;
    d.timing.gpu_finish_us=frame*50000+40000-saving;d.timing.vblank_us=11000+saving;
    d.frame.cpu_us[FPS_CPU_DRAW+GFX_STAGE]=submit_sample.mode==ISO_CITY_BYPASS ? 1000:5000;
    d.frame.stage_draws=submit_sample.batches+4;
#endif
#if JGR_CITY_HYPOTHESES
    d.timing.gpu_finish_us=frame*50000+40000+(profile_mode ? 500:0);
    d.timing.vblank_us=11000-(profile_mode ? 500:0);
    d.frame.cpu_us[FPS_CPU_DRAW+GFX_STAGE]=profile_mode ? 5500:5000;
    d.city.calibration_steps=1025;d.city.calibration_us=500;
    if(profile_mode) {
        CityTiming *t=&d.city.timing;
        t->enabled=t->prepare_spans=t->draw_spans=1;t->prepare_us=1000;t->draw_us=5500;
        t->clock_reads=profile_mode==64 ? 80:600;t->phase_us[CITY_SETUP]=1000;
        if(profile_mode==64){t->phase_us[CITY_GEOMETRY]=3000;t->phase_us[CITY_INDICES]=500;t->phase_us[CITY_TRAVERSAL]=2000;}
        else {t->phase_us[CITY_MATERIAL]=800;t->phase_us[CITY_SUBMISSION]=1200;t->phase_us[CITY_TRAVERSAL]=3500;}
    }
#endif
#if JGR_GPU_FOCUS
    for(unsigned i=0;i<GPU_FOCUS_COUNT;i++) {
        /* One absent pass must be reported as unexercised, not cheap. */
        d.timing.gpu_focus.calls[i]=i==2 ? 0:i+1;
        d.timing.gpu_focus.bytes[i]=d.timing.gpu_focus.calls[i]*40;
        d.timing.gpu_focus.visits[i]=1;
    }
#endif
    return d;
}
int main(void)
{
    Level l={0};SpikeDetail d=detail(0);
    isolation_button();assert(isolation_check(&l,&d,0)==0 && !enabled && !io_calls);
    isolation_button();assert(isolation_check(&l,&d,1)==0 && enabled && !mask && !io_calls);
    for(unsigned f=0;f<ISO_WINDOWS*(ISO_SETTLE+ISO_SAMPLES);f++) {
        unsigned final=f+1==ISO_WINDOWS*(ISO_SETTLE+ISO_SAMPLES);
        d=detail(f);l.pl.logic_tick=f+2;
        int result=isolation_check(&l,&d,1);assert(result==(final ? 2:0));
        if(!final)assert(!io_calls && !paused);
    }
    assert(isolation_run.completed && !enabled && isolation_last_ok && isolation_last_slot==1 && resumes==1);
    for(unsigned i=0;i<ISO_WINDOWS;i++) {
        assert(isolation_windows[i].count==ISO_SAMPLES);
        assert(isolation_samples[i][0].frame==i*(ISO_SETTLE+ISO_SAMPLES)+ISO_SETTLE);
        assert(isolation_samples[i][0].overlap_ticks==2);
    }
    /* New run does not inherit a completion. Cancellation saves only the
       samples already retired and always restores full rendering. */
    isolation_button();assert(!isolation_check(&l,&d,1));
    for(unsigned f=0;f<ISO_SETTLE+3;f++){d=detail(f);l.pl.logic_tick=f+1;assert(!isolation_check(&l,&d,1));}
    isolation_button();assert(isolation_check(&l,&d,1)==2);
    assert(!enabled && !isolation_run.completed && isolation_run.cancelled && isolation_last_ok && isolation_last_slot==2);
    isolation_button();assert(!isolation_check(&l,&d,1));d.timing.probe_token=0;
    assert(isolation_check(&l,&d,1)==2 && !enabled && isolation_last_slot==3);
    isolation_button();assert(!isolation_check(&l,&d,1));spike_generation++;
    assert(isolation_check(&l,&d,1)==2 && !enabled && isolation_last_slot==4);
    isolation_button();assert(!isolation_check(&l,&d,1));shot_fail=1;
    assert(isolation_check(&l,&d,0)==2 && !enabled && !isolation_last_ok && isolation_last_slot==5);
    assert(!paused && resumes==5);
    puts("runtime collection/save/cancel/failure checks passed");return 0;
}
