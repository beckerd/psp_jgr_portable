#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <limits.h>
#include "fps_profile.h"
#include "fps_counter.h"
#include "fps_player_scope.h"
#include "fps_player_detail.h"
#include "fps_render_detail.h"
#include "stage.h"
#include "charanim.h"
#include "level_shadow_draw.h"
#include "shadow_frame.h"
static ShadowFrameStats shadow_frame_work={.submitted=12,.ready=9,.late=3,.ready_by_refresh=8,.max_ready_age=3,
    .partition_requested=4,.partition_admitted=2,.partition_ready=1,
    .city_submitted=4,.city_ready=3,.city_ready_by_refresh=3,.city_blank=1,.city_filtered=5,
    .actor_submitted=7,.actor_ready=6,.actor_ready_by_refresh=5,.actor_blank=2,
    .actor_draw_age0=4,.actor_draw_age1=3,.actor_draw_age2plus=2,.actor_draw_max_age=5};
void shadow_frame_stats(ShadowFrameStats *out){*out=shadow_frame_work;}
static char output[32768];static unsigned used,clock_reads,snapshots;
static FpsMissionPacing motion_pacing;
void fps_take_motion_pacing(FpsMissionPacing out)
{memcpy(out,motion_pacing,sizeof motion_pacing);memset(motion_pacing,0,sizeof motion_pacing);}
static LevelShadowProfile shadow_work;static unsigned shadow_snapshots;
void level_shadow_draw_profile(LevelShadowProfile *out)
{*out=shadow_work;memset(&shadow_work,0,sizeof shadow_work);shadow_snapshots++;}
#if JGR_SHADOW_COST
static ShadowCostTotal cost_work;
unsigned shadow_cost_storage(void){return 8192;}
void shadow_cost_snapshot(unsigned stage,int gameplay,ShadowCostTotal *out)
{memset(out,0,sizeof *out);if(stage==5 && gameplay){*out=cost_work;memset(&cost_work,0,sizeof cost_work);}}
#endif
static StageProfile stage_work;
static StagePrepareProfile prepare_work;
static StageDistanceProfile distance_work;
static unsigned plan_work[6],prepare_reuse[6],replay_work[8],frustum_work[6];
void stage_profile_totals(StageProfile *out){*out=stage_work;snapshots++;}
void stage_prepare_totals(StagePrepareProfile *out){*out=prepare_work;snapshots++;}
void stage_distance_totals(StageDistanceProfile *out){*out=distance_work;snapshots++;}
void stage_city_plan_totals(unsigned out[6]){memcpy(out,plan_work,sizeof plan_work);snapshots++;}
void stage_prepare_reuse_totals(unsigned out[6]){memcpy(out,prepare_reuse,sizeof prepare_reuse);snapshots++;}
void stage_frustum_totals(unsigned out[6]){memcpy(out,frustum_work,sizeof frustum_work);snapshots++;}
void stage_replay_totals(unsigned out[8]){memcpy(out,replay_work,sizeof replay_work);snapshots++;}
void stage_partial_totals(unsigned out[6]){memset(out,0,6*sizeof *out);}
void chars_static_props_totals(unsigned out[6]){memset(out,0,6*sizeof *out);}
void chars_material_fast_totals(unsigned out[4]){memset(out,0,4*sizeof *out);}
void chars_material_me_totals(unsigned out[6]){memset(out,0,6*sizeof *out);}
void ge_writeback_range_totals(unsigned out[3]){memset(out,0,3*sizeof *out);}
void audio_player_spatial_totals(unsigned out[2]){memset(out,0,2*sizeof *out);}
void kogane_house_visual_totals(unsigned out[3]){memset(out,0,3*sizeof *out);}
static unsigned sceKernelGetSystemTimeLow(void){clock_reads++;return 0;}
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
#include "runtime_fps.inc"
static void present(unsigned stage,uint32_t now)
{fps_profile_frame_begin(now);fps_profile_gameplay(stage,1);fps_profile_submit();fps_profile_present(now,0,0);}
int main(void)
{
    /* Disabled scopes and safe-point counter snapshots must read no clock. */
    FPS_PHASE(FPS_CPU_LOGIC);FPS_PROP_PHASE(FPS_PROP_TRAFFIC);
    FPS_PLAYER_SCOPE(a,FPS_PLAYER_WORLD);FPS_PLAYER_DETAIL(b,FPS_DETAIL_BODY);
    FPS_RENDER_DETAIL(c,FPS_RENDER_PICKUPS);
    FpsFrameSummary s;fps_profile_summary(0,&s);assert(!s.frames);
    uint32_t now=UINT32_MAX-10000u;present(1,now);
    for(unsigned i=0;i<120;i++){now+=33333;present(1,now);}
    fps_profile_summary(0,&s);assert(s.frames==120 && s.elapsed_us==120ull*33333 && s.worst_us==33333);
    assert(!s.over_50ms && !s.over_100ms && !used && !snapshots && !clock_reads);
    /* Next-frame logic must not relabel the pending presentation. */
    fps_profile_frame_begin(now);fps_profile_gameplay(1,1);fps_profile_submit();
    fps_profile_frame_begin(now);fps_profile_gameplay(2,1);now+=50001;fps_profile_present(now,0,0);
    fps_profile_summary(1,&s);assert(s.frames==121 && s.over_50ms==1 && !s.over_100ms);
    fps_profile_submit();now+=1000000;fps_profile_present(now,0,0);
    fps_profile_summary(2,&s);assert(!s.frames); /* changed stage excludes the boundary */
    now+=100001;present(2,now);fps_profile_summary(2,&s);assert(s.frames==1 && s.over_100ms==1);
    fps_profile_break();now+=2000000;present(2,now);now+=40000;present(2,now);
    fps_profile_summary(2,&s);assert(s.frames==2 && s.elapsed_us==140001);
    fps_profile_gameplay(0,0);now+=2000000;present(1,now);now+=33333;present(1,now);
    fps_profile_summary(0,&s);assert(s.frames==124 && s.over_50ms==2 && s.over_100ms==1);
    assert(s.worst_us==100001);
    fps_profile_summary(99,&s);assert(!s.frames && !s.elapsed_us);
    /* Exercise the real checkpoint and its 512-byte line buffer with the
       largest counters. Snapshots must not reset render work or add clocks. */
    memset(&stage_work,0xff,sizeof stage_work);memset(&prepare_work,0xff,sizeof prepare_work);
    memset(plan_work,0xff,sizeof plan_work);memset(prepare_reuse,0xff,sizeof prepare_reuse);
    memset(replay_work,0xff,sizeof replay_work);
    memset(frustum_work,0xff,sizeof frustum_work);
    memset(&distance_work,0xff,sizeof distance_work);
    StageProfile before_stage=stage_work;StagePrepareProfile before_prepare=prepare_work;
    StageDistanceProfile before_distance=distance_work;
    memset(&shadow_work,0xff,sizeof shadow_work);
    shadow_work.timed_frames=2;shadow_work.prepare_us=400;shadow_work.submit_us=100;
#if JGR_SHADOW_COST
    memset(&cost_work,0xff,sizeof cost_work);cost_work.samples=2;
    cost_work.prepare_us=400;cost_work.phase_us[SC_CITY_TRANSFORM]=100;cost_work.phase_us[SC_VOLUME]=200;
    cost_work.phase_us[SC_WORLD_SUBMIT]=30;cost_work.phase_us[SC_ACTOR_SUBMIT]=10;
#endif
    assert(!runtime_verbose);runtime_log_deferred=1;runtime_log("gameplay event\n");
    assert(!used && !snapshots && !clock_reads);
    FpsPlayerPosition idle={0,0,0,1},skater={0,0,1,1},absent={0};
    assert(!fps_motion_interval(motion_pacing,absent,idle,100));
    fps_motion_interval(motion_pacing,idle,idle,2);
    fps_motion_interval(motion_pacing,idle,skater,3);
    FpsMotionPacing *moving=fps_motion_interval(motion_pacing,skater,idle,4);
    assert(moving==&motion_pacing[FPS_MOTION_GUM_THIRD][1]);
    FpsPlayerPosition first={0,0,1,FPS_MOTION_SHIBUYA_FIRST};
    assert(!fps_motion_interval(motion_pacing,skater,first,3));
    FpsPlayerPosition grounded=first;
    first.y=36.358261f;grounded.y=36.358257f;
    assert(fps_motion_interval(motion_pacing,first,grounded,2)==&motion_pacing[FPS_MOTION_SHIBUYA_FIRST][0]);
    FpsPlayerPosition airborne=grounded;airborne.y+=1;
    assert(fps_motion_interval(motion_pacing,grounded,airborne,3)==&motion_pacing[FPS_MOTION_SHIBUYA_FIRST][1]);
    moving->samples=2;moving->before_fence_us=54000;moving->fence_wait_us=12000;
    motion_pacing[FPS_MOTION_SHIBUYA_FIRST][1].shadow[1]=(FpsShadowPacing){2,72000,2000,4000,7000,3000,2400};
    gum_shadow_record(5,SHADOW_DRAWN_SKATER,0);
    char batch[LOG_BATCH_SIZE];log_batch=batch;runtime_log_checkpoint("pause");
    assert(strstr(output,"motion=still frames=1 vblanks=2 two=1 three=0 four_plus=0"));
    assert(strstr(output,"motion=moving frames=2 vblanks=7 two=0 three=1 four_plus=1"));
    assert(strstr(output,"SHIBUYA_FRAME_PACING reason=pause mission=S1M01 set=0 motion=still frames=1"));
    assert(strstr(output,"motion=moving samples=2 avg_before_ge_fence_us=27000 avg_ge_fence_wait_us=6000"));
    assert(strstr(output,"TUTORIAL_SHADOW_JOBS reason=pause requested=4 admitted=2 completed=1"));
    assert(strstr(output,"SHIBUYA_SHADOW_WORKER reason=pause city_submitted="));
    assert(strstr(output,"SHIBUYA_SHADOW_PACING reason=pause motion=moving missed_30=1 samples=2 before_fence_us=36000 fence_wait_us=1000 shadow_cpu_us=2000 world_tri=3500 receiver_tri=1500 retained_city_vertices=1200"));
    assert(strstr(output,"gameplay event\n") && strstr(output,"frames=124"));
    assert(strstr(output,"cpu_scopes=0 city_samples=0") && snapshots==7);
    assert(strstr(output,"SHADOW_ME reason=pause submitted=12 ready=9 late=3"));
    assert(strstr(output,"SHADOW_REFRESH reason=pause city_period=3 city_submitted=4 city_ready=3 city_ready_by_refresh=3"));
    assert(strstr(output,"city_blank=1 city_filtered_ranges=5 city_all_filtered=0 actor_period=1 actor_submitted=7 actor_ready=6 actor_ready_by_refresh=5 actor_blank=2"));
    assert(strstr(output,"actor_draw_age0=4 actor_draw_age1=3 actor_draw_age2plus=2 actor_draw_max_age=5 since_checkpoint=1\n"));
    assert(strstr(output,"period=1 ready_by_refresh=8 max_ready_age=3 since_checkpoint=1"));
    const char *shadow_line=strstr(output,"SHADOW_SUMMARY reason=pause");assert(shadow_line);
    const char *shadow_end=strchr(shadow_line,'\n');assert(shadow_end && shadow_end-shadow_line<512);
    const char *shadow_tail=strstr(shadow_line,"gpu_time_included=0");assert(shadow_tail && shadow_tail<shadow_end);
    assert(strstr(shadow_line,"sampled=2 period=32 prepare_sample_ms=0.200 submit_cpu_sample_ms=0.050"));
    assert(strstr(shadow_line,"actor_passes_skipped=4294967295 overflow=4294967295"));
    assert(strstr(shadow_line,"selective_meshes=4294967295 retained_triangles=4294967295"));
    assert(shadow_snapshots==1 && !shadow_work.frames && !shadow_work.prepare_us);
#if JGR_SHADOW_COST
    const char *cost_tags[]={"SHADOW_COST reason=", "SHADOW_COST_PREP", "SHADOW_COST_CLIP", "SHADOW_COST_OBSERVER",
        "SHADOW_COST_WORK", "SHADOW_COST_INPUT", "SHADOW_COST_WORST stage=", "SHADOW_COST_WORST_CLIP", "SHADOW_COST_CALLS", "SHADOW_COST_CLIP_CALLS"};
    const char *cost_tails[]={"gpu_time_included=0","exclusive=1","receiver_mark_calls_timed=0","since_checkpoint=1",
        "sample_totals=1","sample_totals=1","unit=us","unit=us","sample_totals=1","sample_totals=1"};
    for(unsigned i=0;i<10;i++) {
        const char *line=strstr(output,cost_tags[i]);assert(line);
        const char *end=strchr(line,'\n'),*tail=strstr(line,cost_tails[i]);assert(end && end-line<512 && tail && tail<end);
    }
    assert(strstr(output,"prepare_ms=0.200 submit_cpu_ms=0.020"));
    assert(strstr(output,"city_transform_ms=0.050") && strstr(output,"volume_ms=0.100"));
    assert(strstr(output,"character_mask=ffffffff") && !cost_work.frames);
#endif
    const char *tags[]={"CITY_PLAN_TOTALS","STAGE_RENDER_TOTALS","STAGE_VERTEX_TOTALS","STAGE_CULL_TOTALS",
        "STAGE_PROP_TOTALS","CITY_PREP_TOTALS","CITY_PREP_REUSE_TOTALS","CITY_REPLAY_TOTALS","CITY_DISTANCE_TOTALS","CITY_FRUSTUM_TOTALS"};
    for(unsigned i=0;i<sizeof tags/sizeof *tags;i++) {
        const char *line=strstr(output,tags[i]);assert(line);
        const char *end=strchr(line,'\n');assert(end && end-line<512);
        const char *tail=strstr(line,i>=1 && i<=4 ? "since_reset=1":"lifetime=1");
        assert(tail && tail<end); /* Every record survived without truncation. */
    }
    assert(strstr(output,"draws=4294967295") && strstr(output,"guard_classifications=4294967295"));
    assert(strstr(output,"build_classifications=4294967295") && strstr(output,"avoided_clip_candidates=4294967295"));
    assert(!memcmp(&stage_work,&before_stage,sizeof stage_work));
    assert(!memcmp(&prepare_work,&before_prepare,sizeof prepare_work));
    assert(!memcmp(&distance_work,&before_distance,sizeof distance_work));
    assert(strstr(output,"object_tests=4294967295") && strstr(output,"batch_tests=4294967295"));
    assert(strstr(output,"object_reject_hits=4294967295") && strstr(output,"group_hits=4294967295"));
    for(unsigned i=0;i<6;i++)assert(plan_work[i]==UINT_MAX && prepare_reuse[i]==UINT_MAX && frustum_work[i]==UINT_MAX);
    for(unsigned i=0;i<8;i++)assert(replay_work[i]==UINT_MAX);
    assert(!runtime_log_queue.used && !log_batch_used && !clock_reads);
    memset(&shadow_frame_work,0xff,sizeof shadow_frame_work);
    unsigned before=used;runtime_log_checkpoint("exit");
    const char *refresh=strstr(output+before,"SHADOW_REFRESH reason=exit");assert(refresh);
    const char *refresh_end=strchr(refresh,'\n'),*refresh_tail=strstr(refresh,"actor_draw_max_age=4294967295 since_checkpoint=1\n");
    assert(refresh_end && refresh_end-refresh<512 && refresh_tail && refresh_tail<refresh_end);
    assert(!strstr(output+before,"FPS_FRAME_SUMMARY") && snapshots==14);
    assert(strstr(output+before,"sampled=0 period=32 prepare_sample_ms=0.000 submit_cpu_sample_ms=0.000"));
    assert(shadow_snapshots==2);
    before=used;logfd=-1;runtime_log_checkpoint("unavailable");
    assert(used==before && snapshots==14 && shadow_snapshots==2);logfd=1;
    /* Safe-point time and the first resumed presentation remain excluded. */
    runtime_log_deferred=1;now+=2000000;present(1,now);now+=40000;present(1,now);
    fps_profile_summary(0,&s);assert(s.frames==125 && s.worst_us==100001);
    assert(used==before && snapshots==14 && !clock_reads);log_batch=NULL;
    /* Only consecutive active presentations in the same Grind sector count. */
    const unsigned zones[]={59,59,64,64,59,59};
    for(unsigned i=0;i<6;i++) {
        now+=(i==3 ? 50000:33367);
        fps_profile_frame_begin(now);fps_profile_gameplay(6,1);
        fps_profile_grind_zone(zones[i]);fps_profile_submit();fps_profile_present(now,0,0);
        if(i==4)fps_profile_break();
    }
    assert(fps_profile_zone_summary(59,&s)==1 && s.frames==1 && s.elapsed_us==33367);
    assert(fps_profile_zone_summary(64,&s)==0 && s.frames==1 && s.elapsed_us==50000);
    assert(fps_profile_zone_summary(60,&s)==0 && !s.frames);
    FpsFrameSummary gameplay;fps_profile_summary(0,&gameplay);
    for(unsigned i=0;i<3;i++) {
        now+=33367;fps_profile_frame_begin(now);fps_profile_title_logo();
        fps_profile_submit();fps_profile_present(now,0,0);
    }
    fps_profile_summary(FPS_SUMMARY_TITLE_LOGO,&s);assert(s.frames==2 && s.elapsed_us==66734);
    fps_profile_summary(0,&s);assert(s.frames==gameplay.frames && s.elapsed_us==gameplay.elapsed_us);
    runtime_log_checkpoint("title_exit");
    assert(strstr(output,"FPS_TITLE_LOGO reason=title_exit frames=2 elapsed_us=66734"));
    now+=2000000;present(1,now);fps_profile_summary(0,&s);assert(s.frames==gameplay.frames);
    assert(!clock_reads);
    puts("summary-only FPS checks passed");return 0;
}
