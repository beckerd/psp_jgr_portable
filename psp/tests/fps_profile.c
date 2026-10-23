#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fps_profile.h"
#include "sky_me.h"
#include "charanim.h"
#include "traffic_draw_profile.h"
#include "stage.h"
void stage_prepare_totals(StagePrepareProfile *out){*out=(StagePrepareProfile){0};}
void chars_traffic_reuse_totals(CharTrafficReuseProfile *out){*out=(CharTrafficReuseProfile){0};}
void traffic_draw_totals(TrafficDrawProfile *out){*out=(TrafficDrawProfile){0};}
void sky_me_profile(SkyMeProfile *out){*out=(SkyMeProfile){0};}

static char output[65536];
static unsigned used;
static unsigned test_time,test_clock_reads;
static unsigned sceKernelGetSystemTimeLow(void){test_clock_reads++;return test_time;}
#include "fps_player_scope.h"
#ifdef TEST_LOG_CHECKPOINT
static int logfd=1,spike_enabled;
static unsigned spike_log_us,spike_log_calls,spike_log_bytes,spike_log_errors;
enum {HANG_LOG_IO=1};
static unsigned hang_mark(unsigned phase){return phase;}
static int sceIoWrite(int fd,const void *data,unsigned bytes)
{
    assert(fd==1 && bytes<sizeof output-used);
    memcpy(output+used,data,bytes);used+=bytes;output[used]=0;return bytes;
}
static void runtime_fps_dump(const char *reason);
#include "runtime_log.inc"
#else
static void runtime_log(const char *format,...)
{
    va_list args;va_start(args,format);
    int n=vsnprintf(output+used,sizeof output-used,format,args);va_end(args);
    assert(n>=0 && (unsigned)n<sizeof output-used);used+=(unsigned)n;
}
#endif
#include "runtime_fps.inc"

static void present(unsigned stage,uint32_t now)
{
    fps_profile_gameplay(stage,1);fps_profile_work(300,100,3,1);
    fps_profile_submit();fps_profile_present(now,1000,2000);
}
static FpsProfileTotal total(unsigned stage)
{FpsProfileTotal t;fps_profile_total(stage,&t);return t;}

static void cadence(unsigned us)
{
    for(unsigned i=0;i<=60;i++)present(1,100+i*us);
    FpsProfileTotal t=total(0);FpsProfileWindow w;
    assert(t.frames==60 && t.elapsed_us==60u*us && t.worst_us==us);
    assert(t.ge_us==60000 && t.vblank_us==120000);
    assert(t.ped_wait_us==18000 && t.render_wait_us==6000);
    assert(t.ped_jobs==180 && t.ped_fallbacks==60);
    assert(t.over_50ms==0 && t.over_100ms==0);
    assert(total(1).elapsed_us==t.elapsed_us && total(2).frames==0);
    assert(fps_profile_window_count()==1 && fps_profile_window(1,&w));
    assert(w.stage==1 && w.total.frames==60 && w.total.elapsed_us==t.elapsed_us);
    assert(used==0); /* Sampling never formats or writes a log. */
}
static void boundaries(void)
{
    present(1,100);present(1,40100);
    fps_profile_gameplay(1,1);fps_profile_submit();
    fps_profile_break(); /* Pause I/O invalidates an already submitted frame. */
    fps_profile_present(10000000,1,2);
    present(1,20000000);present(1,20040000);
    fps_profile_gameplay(1,0);fps_profile_submit();fps_profile_present(30000000,1,2);
    present(1,40000000);present(1,40040000);
    present(2,50000000);present(2,50050000);
    fps_profile_break();
    assert(total(0).frames==4 && total(0).elapsed_us==170000);
    assert(total(1).frames==3 && total(2).frames==1);
    assert(total(0).worst_us==50000 && fps_profile_window_count()==4);
    for(unsigned i=1;i<=4;i++) {
        FpsProfileWindow w;assert(fps_profile_window(i,&w));
        assert(w.total.frames==1 && w.stage==(i==4 ? 2:1));
    }
}
static void latching(void)
{
    present(1,100);
    fps_profile_gameplay(1,1);fps_profile_work(300,100,3,1);fps_profile_submit();
    /* Next frame's metadata must not relabel the previous presentation. */
    fps_profile_gameplay(2,1);fps_profile_work(900,400,5,2);
    fps_profile_present(40100,1000,2000);
    fps_profile_submit();fps_profile_present(80100,2000,3000);
    present(2,120100);
    assert(total(1).frames==1 && total(1).ped_wait_us==300);
    assert(total(2).frames==1 && total(2).ped_wait_us==300);
    /* A menu which never arms gameplay must not inherit its predecessor. */
    fps_profile_submit();fps_profile_present(9000000,1,2);
    present(2,10000000);present(2,10040000);
    assert(total(0).frames==3 && total(0).elapsed_us==120000);
}
static void wrap_and_hitches(void)
{
    uint32_t now=UINT32_MAX-20000u;present(1,now);
    now+=40000;present(1,now);present(1,now); /* zero interval ignored */
    now+=50001;present(1,now);now+=100001;present(1,now);
    assert(total(0).frames==3 && total(0).elapsed_us==190002);
    assert(total(0).over_50ms==2 && total(0).over_100ms==1);
    for(unsigned i=0;i<100000;i++){now+=50000;present(1,now);}
    assert(total(0).frames==100003 && total(0).elapsed_us==UINT64_C(5000190002));
    assert(total(0).worst_us==100001 && total(0).over_50ms==2);
}
static void cpu_phases_and_scene(void)
{
    present(1,100);
    fps_profile_frame_begin(1000);
    fps_profile_phase(FPS_CPU_LOGIC+LOGIC_PLAYER,1100);
    fps_profile_gameplay(1,1); /* Must retain logic collected before eligibility. */
    fps_profile_stop(1300);
    fps_profile_phase(FPS_CPU_CITY_PREP,2000); /* Display wait is unmeasured here. */
    fps_profile_phase(FPS_CPU_PED_PROXIES,2300);
    fps_profile_phase(FPS_CPU_PED_OCCLUSION,2400);
    fps_profile_phase(FPS_CPU_POSE_PREP,3000);
    fps_profile_phase(FPS_CPU_PED_QUEUE,3200);
    fps_profile_phase(FPS_CPU_NPC_DRAW,3400);
    fps_profile_phase(FPS_CPU_PED_SUBMIT,3500);
    fps_profile_phase(FPS_CPU_DRAW+GFX_STAGE,3600);fps_profile_stop(4000);
    FpsProfileScene scene={.frame=101,.zone=24,.position={1,2,3},.eye={4,5,6},.forward_z=1};
    fps_profile_scene(&scene,12,3000,1,0);fps_profile_work(700,100,4,0);fps_profile_submit();
    /* Following logic can run before the preceding list is presented. */
    fps_profile_frame_begin(5000);fps_profile_phase(FPS_CPU_LOGIC+LOGIC_PLAYER,5100);
    fps_profile_stop(5400);fps_profile_gameplay(1,1);
    scene.frame=102;scene.position[0]=10;fps_profile_scene(&scene,8,2000,0,1);
    fps_profile_present(40100,1,2);
    FpsProfileTotal t=total(0);
    assert(t.cpu_us[LOGIC_OTHER]==100 && t.cpu_us[LOGIC_PLAYER]==200);
    assert(t.player_us[FPS_PLAYER_REMAINDER]==200);
    assert(t.cpu_us[FPS_CPU_CITY_PREP]==300 && t.cpu_us[FPS_CPU_PED_OCCLUSION]==600);
    assert(t.cpu_us[FPS_CPU_PED_PROXIES]==100 && t.cpu_us[FPS_CPU_POSE_PREP]==200);
    assert(t.cpu_us[FPS_CPU_PED_QUEUE]==200 && t.cpu_us[FPS_CPU_NPC_DRAW]==100);
    assert(t.cpu_us[FPS_CPU_PED_SUBMIT]==100 && t.cpu_us[FPS_CPU_DRAW+GFX_STAGE]==400);
    assert(t.sky_drawn==1 && !t.sky_cpu && t.ped_drawn==12 && t.city_triangles==3000);
    fps_profile_submit();fps_profile_present(120100,3,4);fps_profile_break();
    FpsProfileWindow w;assert(fps_profile_window(1,&w));
    assert(w.total.frames==2 && w.worst_scene.frame==102 && w.worst_scene.position[0]==10);
    t=total(0);assert(t.cpu_us[LOGIC_OTHER]==200 && t.cpu_us[LOGIC_PLAYER]==500);
    assert(t.player_us[FPS_PLAYER_REMAINDER]==500);
    assert(t.sky_drawn==1 && t.sky_cpu==1 && t.ped_drawn==20 && t.city_triangles==5000);
    /* A wrapping clock and a discarded pause frame cannot leak into a sample. */
    fps_profile_frame_begin(UINT32_MAX-10);fps_profile_stop(9);fps_profile_gameplay(1,1);
    fps_profile_break();present(1,130000);present(1,170000);
    assert(total(0).cpu_us[LOGIC_OTHER]==200);
}
static void early_world_return(void)
{
    FPS_PLAYER_SCOPE(world,FPS_PLAYER_WORLD);test_time+=10;
    {FPS_PLAYER_SCOPE(wait,FPS_PLAYER_NPC_WAIT);test_time+=7;}
    test_time+=3;return; /* Cleanup must restore the enclosing player bucket. */
}
static void player_split(void)
{
    present(1,100);fps_profile_frame_begin(1000);
    fps_profile_phase(LOGIC_PLAYER,1100);test_time=1110;early_world_return();
    test_time=1140;
    {FPS_PLAYER_SCOPE(contacts,FPS_PLAYER_PROP_CONTACTS);test_time=1150;
        {FPS_PLAYER_SCOPE(vehicles,FPS_PLAYER_VEHICLE_CONTACTS);test_time=1170;}
        test_time=1180;}
    test_time=1190;{FPS_PLAYER_SCOPE(camera,FPS_PLAYER_CAMERA);test_time=1205;}
    test_time=1210;{FPS_PLAYER_SCOPE(audio,FPS_PLAYER_AUDIO);test_time=1220;}
    test_time=1230;{FPS_PLAYER_SCOPE(traffic,FPS_PLAYER_TRAFFIC);test_time=1250;}
    fps_profile_traffic(7,1,0,0,0,1,0);fps_profile_traffic(3,0,1,2,1,0,2);
    fps_profile_player_ticks(2);fps_profile_stop(1300);
    fps_profile_gameplay(1,1);fps_profile_submit();
    /* A rival/world callback in following logic cannot alter the pending
       sample, read the player clock, or count its actor ticks. */
    fps_profile_frame_begin(2000);fps_profile_phase(LOGIC_RIVALS,2000);
    unsigned reads=test_clock_reads;early_world_return();fps_profile_player_ticks(4);
    fps_profile_traffic(999,999,999,999,999,999,999);
    assert(test_clock_reads==reads);fps_profile_present(40100,0,0);
    FpsProfileTotal t=total(0);
    const unsigned expected[FPS_PLAYER_PHASES]={95,7,13,20,20,20,15,10};
    unsigned sum=0;for(unsigned i=0;i<FPS_PLAYER_PHASES;i++){assert(t.player_us[i]==expected[i]);sum+=t.player_us[i];}
    assert(sum==t.cpu_us[LOGIC_PLAYER] && sum==200);
    assert(t.player_ticks==2 && t.player_tick_frames==1 && t.player_multi_tick_frames==1 && t.player_max_ticks==2);
    assert(!t.player_zero_tick_frames);
    assert(t.traffic_wait_us==10 && t.traffic_jobs==1 && t.traffic_fallbacks==1);
    assert(t.traffic_detail_fallbacks==2 && t.traffic_late==1 && t.traffic_prefetched==1 && t.traffic_invalidated==2);
    fps_profile_phase(LOGIC_PLAYER,2100);fps_profile_player_ticks(0);fps_profile_stop(2200);
    fps_profile_gameplay(1,1);fps_profile_submit();fps_profile_present(80100,0,0);
    t=total(0);assert(t.player_ticks==2 && t.player_tick_frames==2 && t.player_zero_tick_frames==1);
    assert(t.player_us[FPS_PLAYER_REMAINDER]==195 && t.cpu_us[LOGIC_PLAYER]==300);
    /* A saved scope may not restore state after a pause/phase transition.
       Timer wrap still conserves exactly the enclosing player's time. */
    fps_profile_frame_begin(UINT32_MAX-20);fps_profile_phase(LOGIC_PLAYER,UINT32_MAX-20);
    FpsPlayerScope stale=fps_profile_player_enter(FPS_PLAYER_WORLD,UINT32_MAX-10);
    fps_profile_stop(9);fps_profile_phase(LOGIC_PLAYER,20);
    fps_profile_player_leave(&stale,30);fps_profile_stop(40);
    fps_profile_gameplay(1,1);fps_profile_submit();fps_profile_present(120100,0,0);
    t=total(0);assert(t.player_us[FPS_PLAYER_WORLD]==33 && t.player_us[FPS_PLAYER_REMAINDER]==225);
    assert(t.cpu_us[LOGIC_PLAYER]==350 && t.player_tick_frames==2);
    fps_profile_frame_begin(1000);fps_profile_phase(LOGIC_PLAYER,1000);
    stale=fps_profile_player_enter(FPS_PLAYER_CAMERA,1100);fps_profile_player_ticks(4);
    fps_profile_gameplay(1,1);fps_profile_submit();fps_profile_break();
    fps_profile_frame_begin(2000);fps_profile_phase(LOGIC_PLAYER,2000);
    fps_profile_player_leave(&stale,2100);fps_profile_stop(2200);fps_profile_break();
    assert(total(0).player_ticks==2 && total(0).cpu_us[LOGIC_PLAYER]==350);
    runtime_fps_dump("pause");
    assert(strstr(output,"FPS_CPU_PLAYER kind=SUMMARY reason=pause stage=1"));
    assert(strstr(output,"ticks=2 tick_frames=2 ticks_per_frame=1.000 zero_tick_frames=1 multi_tick_frames=1 max_ticks=2"));
    assert(strstr(output,"player_detail_subset=player_ms player_ticks_scope=player_bucket"));
    assert(strstr(output,"FPS_TRAFFIC_ME kind=SUMMARY reason=pause stage=1"));
    assert(strstr(output,"jobs=1 fallbacks=1 detail_fallbacks=2 late=1 prefetched=1 invalidated=2 blocking=0 wait_scope=poll_cache wait_subset_of_traffic=1"));
}
static void prop_split(void)
{
    present(1,100);fps_profile_frame_begin(1000);
    fps_profile_prop_phase(FPS_PROP_TRAFFIC,1050); /* Outside the parent. */
    fps_profile_phase(FPS_CPU_DRAW+GFX_PROPS,1100);
    test_time=1110;FPS_PROP_PHASE(FPS_PROP_PLACED);
    test_time=1130;FPS_PROP_PHASE(FPS_PROP_TRAFFIC);
    test_time=1160;FPS_PROP_PHASE(FPS_PROP_DOORS_BARRIERS);
    test_time=1200;FPS_PROP_PHASE(FPS_PROP_OTHER_SCENERY);
    test_time=1250;FPS_PROP_PHASE(FPS_PROP_COMBAT);
    fps_profile_phase(FPS_CPU_DRAW+GFX_ACTORS,1310);
    fps_profile_prop_phase(FPS_PROP_TRAFFIC,1400);
    /* The second material pass starts in remainder, not the last child. */
    fps_profile_phase(FPS_CPU_DRAW+GFX_PROPS,1500);
    fps_profile_prop_phase(FPS_PROP_PHASES,1505); /* Invalid child ignored. */
    fps_profile_prop_phase(FPS_PROP_DOORS_BARRIERS,1515);
    fps_profile_prop_phase(FPS_PROP_OTHER_SCENERY,1535);
    fps_profile_stop(1560);fps_profile_prop_phase(FPS_PROP_COMBAT,1600);
    fps_profile_gameplay(1,1);fps_profile_submit();
    /* A later frame must not contaminate the submitted measurements. */
    fps_profile_frame_begin(2000);fps_profile_phase(FPS_CPU_DRAW+GFX_PROPS,2000);
    fps_profile_prop_phase(FPS_PROP_TRAFFIC,2000);fps_profile_stop(9000);
    fps_profile_present(40100,0,0);
    FpsProfileTotal t=total(1);
    assert(t.frames==1 && t.cpu_us[FPS_CPU_DRAW+GFX_PROPS]==270);
    const unsigned expected[FPS_PROP_PHASES]={25,20,30,60,75,60};
    uint64_t sum=0;
    for(unsigned i=0;i<FPS_PROP_PHASES;i++){assert(t.prop_us[i]==expected[i]);sum+=t.prop_us[i];}
    assert(sum==t.cpu_us[FPS_CPU_DRAW+GFX_PROPS] && used==0);
    fps_profile_break();FpsProfileWindow w;assert(fps_profile_window(1,&w));
    assert(!memcmp(w.total.prop_us,t.prop_us,sizeof t.prop_us));
    runtime_fps_dump("pause");
    assert(strstr(output,"FPS_CPU_PROPS kind=SUMMARY reason=pause stage=1"));
    assert(strstr(output,"remainder_ms=0.025 placed_ms=0.020 traffic_draw_ms=0.030 doors_barriers_ms=0.060 other_scenery_ms=0.075 combat_ms=0.060 subset_of=props_ms"));
    assert(strstr(output,"prop_detail_subset=props_ms prop_detail_disjoint=1"));
    /* Pause discarded the unfinished second frame; wrapping the 32-bit
       clock must still partition exactly into the parent on the next one. */
    present(1,100000);fps_profile_frame_begin(UINT32_MAX-30);
    fps_profile_phase(FPS_CPU_DRAW+GFX_PROPS,UINT32_MAX-30);
    fps_profile_prop_phase(FPS_PROP_TRAFFIC,UINT32_MAX-20);fps_profile_stop(9);
    fps_profile_gameplay(1,1);fps_profile_submit();fps_profile_present(140000,0,0);
    t=total(1);assert(t.frames==2 && t.cpu_us[FPS_CPU_DRAW+GFX_PROPS]==310);
    assert(t.prop_us[FPS_PROP_REMAINDER]==35 && t.prop_us[FPS_PROP_TRAFFIC]==60);
}
static void slow_windows(void)
{
    unsigned now=100;present(1,now);
    for(unsigned window=1;window<=25;window++)for(unsigned frame=0;frame<60;frame++) {
        now+=window==1 ? 55000:window==2 ? 60000:window==3 ? 50000:33333;
        fps_profile_frame_begin(now-100);fps_profile_phase(LOGIC_PLAYER,now-90);
        FpsPlayerScope scope=fps_profile_player_enter(FPS_PLAYER_VEHICLE_CONTACTS,now-80);
        fps_profile_player_leave(&scope,now-60);fps_profile_player_ticks(2);fps_profile_stop(now-10);
        fps_profile_phase(FPS_CPU_DRAW+GFX_PROPS,now-10);
        fps_profile_prop_phase(FPS_PROP_TRAFFIC,now-8);fps_profile_stop(now-3);
        fps_profile_gameplay(1,1);
        FpsProfileScene scene={.frame=window*60+frame,.zone=(int)window,.position={window,0,0}};
        fps_profile_scene(&scene,window,1000,1,0);
        fps_profile_submit();fps_profile_present(now,1,2);
    }
    present(1,now+1000000);fps_profile_break();
    FpsProfileWindow w;assert(!fps_profile_window(2,&w));
    assert(fps_profile_slow_window(0,&w) && w.serial==2 && w.total.frames==60 && w.worst_scene.zone==2);
    assert(w.total.player_ticks==120 && w.total.player_multi_tick_frames==60 && w.total.player_max_ticks==2);
    assert(w.total.player_us[FPS_PLAYER_VEHICLE_CONTACTS]==1200);
    assert(w.total.prop_us[FPS_PROP_TRAFFIC]==300 && w.total.cpu_us[FPS_CPU_DRAW+GFX_PROPS]==420);
    assert(fps_profile_slow_window(1,&w) && w.serial==1);
    assert(fps_profile_slow_window(2,&w) && w.serial==3);
    assert(fps_profile_slow_window(3,&w) && w.serial==4);
    assert(!fps_profile_slow_window(4,&w));
    runtime_fps_dump("pause");
    assert(strstr(output,"FPS_SLOW_WINDOW reason=pause stage=1 serial=2 frames=60"));
    assert(strstr(output,"FPS_SCENE kind=SLOW_WINDOW reason=pause stage=1 serial=2"));
    assert(strstr(output,"cpu_phases_disjoint=1 cpu_includes_me_wait=1"));
}
static void retention_and_dump(void)
{
    unsigned now=100;present(1,now);
    for(unsigned i=0;i<1207;i++){now+=40000;present(1,now);}
    assert(used==0 && total(0).frames==1207);
    fps_profile_break();runtime_fps_dump("pause");
    assert(fps_profile_window_count()==21);
    FpsProfileWindow w;
    assert(!fps_profile_window(0,&w) && !fps_profile_window(5,&w));
    assert(fps_profile_window(6,&w) && w.serial==6 && w.total.frames==60);
    assert(fps_profile_window(21,&w) && w.total.frames==7);
    assert(!fps_profile_window(22,&w));
    assert(strstr(output,"windows=21 omitted_windows=5"));
    assert(strstr(output,"FPS_SUMMARY reason=pause stage=0 serial=21 frames=1207 elapsed_us=48280000 fps=25.000 frame_ms=40.000"));
    assert(strstr(output,"ge_wait_ms=1.000 vblank_ms=2.000 ped_wait_ms=0.300 render_wait_ms=0.100"));
    assert(strstr(output,"FPS_WINDOW reason=pause stage=1 serial=21 frames=7"));
    assert(strstr(output,"TRAFFIC_RENDER_REUSE reason=pause all_states=1"));
    assert(strstr(output,"TRAFFIC_DRAW reason=pause scope=since_profile_reset max_distance=700"));
    assert(strstr(output,"CITY_PREP reason=pause all_states=1"));
    unsigned end=used;runtime_fps_dump("exit");assert(used==end);
    present(2,now+10000000);present(2,now+10050000);
    fps_profile_break();runtime_fps_dump("exit");
    assert(strstr(output+end,"omitted_windows=0"));
    assert(strstr(output+end,"FPS_WINDOW reason=exit stage=2 serial=22 frames=1"));
    assert(!strstr(output+end,"FPS_WINDOW reason=exit stage=1"));
}
#ifdef TEST_LOG_CHECKPOINT
static void checkpoint(void)
{
    assert(!runtime_verbose);
    runtime_log_deferred=1;runtime_log("gameplay event\n");
    for(unsigned i=0;i<=60;i++)present(1,100+i*40000);
    assert(used==0);
    /* Both ordinary events and FPS text must survive a formatting batch. */
    char batch[LOG_BATCH_SIZE];log_batch=batch;
    runtime_log_checkpoint("pause");
    assert(strstr(output,"gameplay event\n"));
    assert(strstr(output,"FPS_SUMMARY reason=pause stage=0 serial=1 frames=60 elapsed_us=2400000 fps=25.000"));
    assert(!runtime_log_queue.used && !log_batch_used);
    unsigned end=used;
    runtime_log_deferred=1;
    present(1,9000000);present(1,9040000);
    assert(used==end);
    logfd=-1;runtime_log_checkpoint("unavailable");assert(used==end);
    logfd=1;runtime_log_checkpoint("exit");
    assert(strstr(output+end,"FPS_SUMMARY reason=exit stage=0 serial=2 frames=61 elapsed_us=2440000 fps=25.000"));
    assert(!runtime_log_queue.used && !log_batch_used);
    end=used;runtime_log_checkpoint("exit");
    assert(!strstr(output+end,"FPS_SUMMARY"));log_batch=NULL;
}
#endif
int main(int argc,char **argv)
{
    assert(argc==2);
#ifdef TEST_LOG_CHECKPOINT
    if(!strcmp(argv[1],"checkpoint")){checkpoint();puts("FPS checks passed");return 0;}
#endif
    if(!strcmp(argv[1],"boundaries"))boundaries();
    else if(!strcmp(argv[1],"latching"))latching();
    else if(!strcmp(argv[1],"wrap"))wrap_and_hitches();
    else if(!strcmp(argv[1],"player"))player_split();
    else if(!strcmp(argv[1],"props"))prop_split();
    else if(!strcmp(argv[1],"retention"))retention_and_dump();
    else if(!strcmp(argv[1],"cpu"))cpu_phases_and_scene();
    else if(!strcmp(argv[1],"slow"))slow_windows();
    else cadence((unsigned)strtoul(argv[1],NULL,10));
    puts("FPS checks passed");return 0;
}
