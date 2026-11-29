#include "savings_probe.h"
#include "grind_work.h"
#if JGR_SAVINGS_PROBE
#include "audio.h"
#include "me.h"
#include "pedestrian_me.h"
#include "crash.h"
#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>
#if JGR_GRIND_VIEW_TRIALS
#include "grind_trial_sky.h"
#if JGR_GRIND_ME_TRIALS
#include "grind_render.h"
#include "grind_piece_cache.h"
#include "stage_clip_planes.h"
#endif
#endif

static const char *const names[SAVINGS_MODES]={
    "normal","city_1000","city_800","city_600","existing_LOD_75pct",
    "existing_LOD_50pct","city800_LOD50","hide_buildings","hide_city_scenery",
    "hide_animated_houses","hide_pedestrian_visuals","hide_pickups",
    "hide_world_arrows","hide_skate_mist_bubble","hide_city_draw_keep_prep",
    "hide_actor_draw_keep_pose","hide_wall_graffiti",
    "hide_grind_signs","hold_sign_geometry_keep_UV","hide_lift_draw_keep_collision",
    "hide_light_strip_draw","hide_moving_traffic_draw","hide_shadows","hide_sky_draw_keep_prep",
    "world_viewport_75pct","world_viewport_50pct","city_untextured","hide_city_near","hide_city_far",
    "hide_city_opaque","hide_city_alpha","hide_city_and_signs","signs_CPU_reference","hold_lift_visual_pose",
    "far_city_original_draws",
    "hide_sign_type24","hide_sign_type27","hide_sign_type23","hide_sign_type16","hide_sign_type20","hide_sign_type21",
    "hide_far_backing130_132","hide_far_blue_windows34","hide_far_purple_windows25","hide_far_brick70",
    "hide_far_doors90","hide_far_shopfront64",
    "sign_authored_LOD_50pct","city_authored_LOD_50pct","sign_city_authored_LOD_50pct","city_mip_bias_plus_one",
    "sky_after_opaque_city","freeze_sign_pose_and_UV","hide_sign_placements_21_22_29",
    "ordinary_signs_lifts_lights","ME_signs_only","ME_lifts_only","ME_lights_only","ME_every_frame"
};
#if JGR_GRIND_VIEW_TRIALS
static const struct {unsigned mode;const char *label,*kind;} view_trials[SAVINGS_TEST_MODES]={
#if JGR_GRIND_ME_CADENCE_TRIALS
    {SAVINGS_NORMAL,"Lift 1 sign 3 light 4","baseline"},
    {SAVINGS_GRIND_ME_EVERY_FRAME,"Mixed vs every frame","reference"}
#elif JGR_GRIND_ME_TRIALS
    {SAVINGS_NORMAL,"All three on ME","baseline"},
    {SAVINGS_GRIND_ME_CPU,"Original renderer","reference"},
    {SAVINGS_GRIND_ME_SIGNS_ONLY,"ME signs only","comparison"},
    {SAVINGS_GRIND_ME_LIFTS_ONLY,"ME lifts only","comparison"},
    {SAVINGS_GRIND_ME_LIGHTS_ONLY,"ME lights only","comparison"}
#else
    {SAVINGS_NORMAL,"Normal","baseline"},
    {SAVINGS_GRIND_LATE_SKY,"Sky after buildings","candidate"},
    {SAVINGS_CITY_LOD50,"Earlier building LOD","candidate"},
    {SAVINGS_SIGN_LOD50,"Earlier sign LOD","candidate"},
    {SAVINGS_SIGN_CITY_LOD50,"Both LODs earlier","candidate"},
    {SAVINGS_FREEZE_GRIND_SIGNS,"Freeze sign animation","isolation"},
    {SAVINGS_NO_OCCLUDED_SIGN_GROUP,"Hide three signs","ceiling"},
    {SAVINGS_WORLD75,"75% world viewport","isolation"},
    {SAVINGS_NO_SKY,"Hide sky","ceiling"},
    {SAVINGS_CITY_NO_FAR,"Hide far city","ceiling"}
#endif
};
#elif JGR_GRIND_LOD_TRIALS
static const unsigned test_modes[SAVINGS_TEST_MODES]={
    SAVINGS_NORMAL,SAVINGS_SIGN_LOD50,SAVINGS_CITY_LOD50,SAVINGS_SIGN_CITY_LOD50,SAVINGS_CITY_MIP_BIAS,
    SAVINGS_NO_GRIND_SIGNS,SAVINGS_CITY_NO_FAR
};
#elif JGR_GRIND_HOTSPOTS
static const unsigned test_modes[SAVINGS_TEST_MODES]={
    SAVINGS_NORMAL,SAVINGS_NO_GRIND_SIGNS,SAVINGS_CITY_NO_FAR,
    SAVINGS_SIGN24,SAVINGS_SIGN27,SAVINGS_SIGN23,SAVINGS_SIGN16,SAVINGS_SIGN20,SAVINGS_SIGN21,
    SAVINGS_FAR_BACKING,SAVINGS_FAR_WINDOW34,SAVINGS_FAR_WINDOW25,SAVINGS_FAR_WALL70,
    SAVINGS_FAR_DOOR90,SAVINGS_FAR_SHOPS64
};
#elif JGR_GRIND_FOCUS
static const unsigned test_modes[SAVINGS_TEST_MODES]={
    SAVINGS_NORMAL,SAVINGS_WORLD75,SAVINGS_WORLD50,SAVINGS_CITY_FLAT,SAVINGS_CITY_NO_NEAR,
    SAVINGS_CITY_NO_FAR,SAVINGS_CITY_NO_OPAQUE,SAVINGS_CITY_NO_ALPHA,SAVINGS_NO_CITY_SIGNS,
    SAVINGS_NO_SHADOWS,SAVINGS_NO_GRIND_SIGNS,SAVINGS_HOLD_GRIND_SIGNS,SAVINGS_NO_GRIND_LIFTS,
    SAVINGS_HOLD_LIFTS,SAVINGS_NO_ACTORS
};
#elif JGR_GRIND_PROBE
static const unsigned test_modes[SAVINGS_TEST_MODES]={
    SAVINGS_NORMAL,SAVINGS_NO_GRIND_SIGNS,SAVINGS_HOLD_GRIND_SIGNS,
    SAVINGS_NO_GRIND_LIFTS,SAVINGS_NO_GRIND_LIGHTS,SAVINGS_NO_TRAFFIC,
    SAVINGS_NO_CITY_DRAW,SAVINGS_NO_SHADOWS,SAVINGS_NO_ACTORS,SAVINGS_NO_PEDS,
    SAVINGS_NO_SKY,SAVINGS_NO_ARROWS,SAVINGS_NO_TAGS,SAVINGS_NO_EFFECTS,SAVINGS_NO_PICKUPS
};
#endif
typedef struct {
    unsigned frames,first,last,elapsed,ge,vblank,ticks,peds,fallbacks,sky_cpu;
    unsigned ped_wait,render_wait,traffic_wait,city_triangles;
    unsigned sign_triangles,geometry[FPS_GEOMETRY_GROUPS],house_frames,city_frames,city_reads;
    unsigned cpu[FPS_CPU_PHASES],player[FPS_PLAYER_PHASES],detail[FPS_PLAYER_DETAILS];
    unsigned render[FPS_RENDER_DETAILS],props[FPS_PROP_PHASES],work[FPS_CITY_WORK];
    unsigned cpu_samples[SAVINGS_SAMPLES],elapsed_samples[SAVINGS_SAMPLES];
    unsigned observer,observer_max;
#if JGR_GRIND_VIEW_TRIALS
    unsigned late_sky_frames;
#if JGR_GRIND_ME_TRIALS
    unsigned grind_render[GRIND_RENDER_COUNTERS];
#endif
#endif
    float eye_drift2,clip_drift;
    FpsProfileScene scene;
#if JGR_GRIND_FOCUS
    /* Fine gang samples belong to moving-play windows, not fixed-view
       removal trials. Keep the established probe layout and RAM budget. */
    struct {unsigned us[GRIND_TIMES],work[GRIND_COUNTERS];} focus;
#endif
} SavingsBlock;
static struct {
    SavingsBlock blocks[SAVINGS_BLOCKS];
    unsigned requested,running,ready,saved,slot,error,at,age,stage;
    unsigned frame,pending_block,pending_valid,reference_valid;
    unsigned stops,timeouts,fallbacks,me_available,audio_enabled,ped_enabled;
    float clip[16],reference_clip[16];
    FpsProfileScene reference;
#if JGR_GRIND_VIEW_TRIALS
    float phase_clip[SAVINGS_WARMUP+SAVINGS_SAMPLES][16];
    float pan_span;
    unsigned sky_before;
#if JGR_GRIND_ME_TRIALS
    unsigned grind_before[GRIND_RENDER_COUNTERS];
#endif
#endif
    int io_error;
} probe;
typedef char SavingsBudget[(sizeof probe+sizeof names+256<=SAVINGS_PROBE_BYTES)?1:-1];

/* Baseline, A, baseline, B ... baseline, B, baseline, A, baseline.
   Each candidate has two independent, locally bracketed measurements. */
static unsigned index_at(unsigned block)
{
    if(!(block&1))return SAVINGS_NORMAL;
    unsigned trial=block/2,n=SAVINGS_TEST_MODES-1;
    return trial<n ? trial+1:2*n-trial;
}
static unsigned mode_from_index(unsigned index)
{
#if JGR_GRIND_VIEW_TRIALS
    return view_trials[index].mode;
#elif JGR_GRIND_PROBE
    return test_modes[index];
#else
    return index;
#endif
}
static unsigned mode_at(unsigned block){return mode_from_index(index_at(block));}
unsigned savings_probe_mode(void){return probe.running ? mode_at(probe.at):SAVINGS_NORMAL;}
/* Report only this block's measured presentation intervals. The ordinary
   SELECT average may be disabled and also blends neighboring test modes. */
float savings_probe_fps(void)
{
    if(!probe.running)return 0.f;
    const SavingsBlock *b=probe.blocks+probe.at;
    return b->frames && b->elapsed ? (1000000.f*b->frames)/b->elapsed:0.f;
}
int savings_probe_active(void){return probe.running || probe.requested;}
int savings_probe_ready(void){return probe.ready;}
int savings_probe_owns_frame(unsigned frame){return probe.pending_valid && probe.frame==frame;}
#if JGR_GRIND_VIEW_TRIALS
unsigned savings_probe_camera_frame(void)
{
    /* Camera prep precedes gfx_begin, where presentation retires the
       submitted frame and advances the block. Keep that normal overlap. */
    return (probe.age+probe.pending_valid)%(SAVINGS_WARMUP+SAVINGS_SAMPLES);
}
#endif
static int health(int initial)
{
    MeProfile m;AudioMeProfile a;me_profile_snapshot(&m);audio_me_profile_read(&a);
    if(initial) {
        probe.stops=m.stops;probe.timeouts=a.timeouts;probe.fallbacks=a.fallbacks;
        probe.me_available=m.available;probe.audio_enabled=a.enabled;
        probe.ped_enabled=pedestrian_me_enabled();
    }
#if JGR_GRIND_VIEW_TRIALS
    int stable=m.available==probe.me_available && a.enabled==probe.audio_enabled &&
        pedestrian_me_enabled()==(int)probe.ped_enabled;
#else
    int stable=m.available && a.enabled && pedestrian_me_enabled();
#endif
    return stable && m.stops==probe.stops &&
        a.timeouts==probe.timeouts && a.fallbacks==probe.fallbacks;
}
void savings_probe_cancel(unsigned reason)
{
    if(!savings_probe_active())return;
    probe.error=reason;probe.requested=probe.running=0;probe.ready=1;
    /* Policies are getters, so every exit immediately restores normal rendering. */
}
void savings_probe_button(void)
{
    if(savings_probe_active()){savings_probe_cancel(1);return;}
    if(probe.ready)return;
    if(probe.saved==2){probe.ready=1;return;} /* retain failed capture for retry */
    memset(&probe,0,sizeof probe);probe.requested=1;
}
void savings_probe_scene(unsigned frame,unsigned stage,int eligible,const float clip[16])
{
    probe.pending_valid=0;
    if(!savings_probe_active())return;
    /* Explicit profiles prevent Kogane category policies from silently
       being reinterpreted as Grind Square component measurements. */
    if(!eligible || stage!=(JGR_GRIND_PROBE ? 6u:2u) || (probe.stage && probe.stage!=stage)) {
        savings_probe_cancel(4);return;
    }
    if(probe.requested) {
        probe.stage=stage;
        if(!health(1)){savings_probe_cancel(3);return;}
        probe.requested=0;probe.running=1;
    }
    memcpy(probe.clip,clip,sizeof probe.clip);probe.frame=frame;
#if JGR_GRIND_VIEW_TRIALS
    probe.sky_before=stage_late_sky_frames();
#if JGR_GRIND_ME_TRIALS
    chars_grind_me_profile(probe.grind_before);
#endif
#endif
    probe.pending_block=probe.at;probe.pending_valid=1;
}
void savings_probe_sample(const FpsProfileTotal *f,const FpsProfileScene *scene)
{
    if(!probe.running || !savings_probe_owns_frame(scene->frame) || probe.pending_block!=probe.at)return;
    unsigned started=sceKernelGetSystemTimeLow();
    /* Duplicate presentation callbacks must never count twice. */
    probe.pending_valid=0;
    if(f->frames!=1 || f->elapsed_us>2500000 || (!JGR_GRIND_PROBE && f->city_profile_frames!=1) || f->city_profile_errors) {
        savings_probe_cancel(5);return;
    }
    if(!probe.reference_valid) {
        probe.reference=*scene;memcpy(probe.reference_clip,probe.clip,sizeof probe.clip);probe.reference_valid=1;
    }
    float eye2=0,clip_drift=0;
    for(unsigned k=0;k<3;k++){float d=scene->eye[k]-probe.reference.eye[k];eye2+=d*d;}
#if JGR_GRIND_VIEW_TRIALS
    float *phase=probe.phase_clip[probe.age];
    if(!probe.at)memcpy(phase,probe.clip,sizeof probe.clip);
    for(unsigned k=0;k<16;k++) {
        float d=fabsf(probe.clip[k]-phase[k]);
        if(!isfinite(d)){savings_probe_cancel(2);return;}
        if(d>clip_drift)clip_drift=d;
        if(!probe.at && k<12 && (k&3)!=3) {
            float span=fabsf(probe.clip[k]-probe.reference_clip[k]);
            if(span>probe.pan_span)probe.pan_span=span;
        }
    }
    if(!isfinite(eye2) || eye2>.000001f || clip_drift>.00025f || scene->zone!=probe.reference.zone ||
       (!probe.at && probe.age+1==SAVINGS_WARMUP+SAVINGS_SAMPLES && probe.pan_span<.0001f)) {
#else
    /* Clip matrix's rotational terms include camera pitch and lens changes.
       Translation has its own world-space eye tolerance. */
    for(unsigned k=0;k<12;k++)if((k&3)!=3) {
        float d=fabsf(probe.clip[k]-probe.reference_clip[k]);if(d>clip_drift)clip_drift=d;
    }
    if(!isfinite(eye2) || !isfinite(clip_drift) || eye2>16.f || clip_drift>.02f || scene->zone!=probe.reference.zone) {
#endif
        savings_probe_cancel(2);return;
    }
    if(++probe.age<=SAVINGS_WARMUP)return;
    SavingsBlock *b=probe.blocks+probe.at;
    if(!b->frames){b->first=scene->frame;b->scene=*scene;}
#if JGR_GRIND_VIEW_TRIALS
    b->late_sky_frames+=stage_late_sky_frames()!=probe.sky_before;
#if JGR_GRIND_ME_TRIALS
    unsigned counters[GRIND_RENDER_COUNTERS];
    chars_grind_me_profile(counters);
    for(unsigned i=1;i<GRIND_RENDER_MAX_TICKS;i++)
        b->grind_render[i]+=counters[i]-probe.grind_before[i];
    b->grind_render[GRIND_RENDER_MEMORY]=counters[GRIND_RENDER_MEMORY];
    b->grind_render[GRIND_RENDER_MAX_TICKS]=counters[GRIND_RENDER_MAX_TICKS];
#endif
#endif
    b->last=scene->frame;
    b->elapsed+=f->elapsed_us;b->ge+=f->ge_us;b->vblank+=f->vblank_us;
    b->ticks+=f->player_ticks;b->peds+=f->ped_drawn;b->fallbacks+=f->ped_fallbacks;b->sky_cpu+=f->sky_cpu;
    b->ped_wait+=f->ped_wait_us;b->render_wait+=f->render_wait_us;b->traffic_wait+=f->traffic_wait_us;
    b->city_triangles+=f->city_triangles;
    b->sign_triangles+=f->grind_sign_triangles;b->house_frames+=f->house_profile_frames;
    b->city_frames+=f->city_profile_frames;b->city_reads+=(unsigned)f->city_clock_reads;
    for(unsigned i=0;i<FPS_GEOMETRY_GROUPS;i++)b->geometry[i]+=f->geometry_triangles[i];
    unsigned cpu=0;
    for(unsigned i=0;i<FPS_CPU_PHASES;i++){b->cpu[i]+=f->cpu_us[i];cpu+=f->cpu_us[i];}
    for(unsigned i=0;i<FPS_PLAYER_PHASES;i++)b->player[i]+=f->player_us[i];
    for(unsigned i=0;i<FPS_PLAYER_DETAILS;i++)b->detail[i]+=f->player_detail_us[i];
    for(unsigned i=0;i<FPS_RENDER_DETAILS;i++)b->render[i]+=f->render_detail_us[i];
    for(unsigned i=0;i<FPS_PROP_PHASES;i++)b->props[i]+=f->prop_us[i];
    for(unsigned i=0;i<FPS_CITY_WORK;i++)b->work[i]+=f->city_work[i];
#if JGR_GRIND_FOCUS
    GrindWork focus={0};
    if(!grind_work_pending(scene->frame,&focus)){savings_probe_cancel(5);return;}
    for(unsigned i=0;i<GRIND_TIMES;i++)b->focus.us[i]+=focus.us[i];
    for(unsigned i=0;i<GRIND_COUNTERS;i++)b->focus.work[i]+=focus.work[i];
#endif
    b->cpu_samples[b->frames]=cpu;b->elapsed_samples[b->frames]=f->elapsed_us;b->frames++;
    if(eye2>b->eye_drift2)b->eye_drift2=eye2;
    if(clip_drift>b->clip_drift)b->clip_drift=clip_drift;
    if(b->frames==SAVINGS_SAMPLES) {
        if(!health(0)){savings_probe_cancel(3);return;}
        probe.age=0;if(++probe.at==SAVINGS_BLOCKS)savings_probe_cancel(0);
    }
    unsigned observer=sceKernelGetSystemTimeLow()-started;
    b->observer+=observer;if(observer>b->observer_max)b->observer_max=observer;
}
static void values(FILE *out,const unsigned *v,unsigned count)
{for(unsigned i=0;i<count;i++)fprintf(out,"%s%u",i?",":"",v[i]);}
static double cpu_ms(const SavingsBlock *b)
{double v=0;for(unsigned i=0;i<FPS_CPU_PHASES;i++)v+=b->cpu[i];return b->frames ? v/(1000.*b->frames):0;}
int savings_probe_lod_result(unsigned mode,float *normal_fps,float *trial_fps)
{
#if JGR_GRIND_LOD_TRIALS
    if(probe.saved!=1 || probe.error || probe.at!=SAVINGS_BLOCKS ||
       !normal_fps || !trial_fps)return 0;
#if !JGR_GRIND_VIEW_TRIALS
    if(mode!=SAVINGS_SIGN_LOD50 && mode!=SAVINGS_CITY_LOD50 &&
       mode!=SAVINGS_SIGN_CITY_LOD50 && mode!=SAVINGS_CITY_MIP_BIAS)return 0;
#endif
    uint64_t normal_us=0,trial_us=0;unsigned normal_frames=0,trial_frames=0,repeats=0;
    for(unsigned i=1;i+1<SAVINGS_BLOCKS;i+=2)if(mode_at(i)==mode) {
        const SavingsBlock *a=probe.blocks+i-1,*b=a+1,*c=b+1;
        if(a->frames!=SAVINGS_SAMPLES || b->frames!=SAVINGS_SAMPLES || c->frames!=SAVINGS_SAMPLES)return 0;
        normal_us+=(uint64_t)a->elapsed+c->elapsed;normal_frames+=a->frames+c->frames;
        trial_us+=b->elapsed;trial_frames+=b->frames;repeats++;
    }
    if(repeats!=2 || !normal_us || !trial_us)return 0;
    *normal_fps=(float)(1000000.*normal_frames/normal_us);
    *trial_fps=(float)(1000000.*trial_frames/trial_us);return 1;
#else
    (void)mode;(void)normal_fps;(void)trial_fps;return 0;
#endif
}
#if JGR_GRIND_VIEW_TRIALS
int savings_probe_view_result(unsigned index,float *normal_fps,float *trial_fps,const char **label)
{
    if(index>=SAVINGS_VIEW_CANDIDATES || !label)return 0;
    const unsigned id=index+1;
    if(!savings_probe_lod_result(view_trials[id].mode,normal_fps,trial_fps))return 0;
    *label=view_trials[id].label;return 1;
}
#endif
int savings_probe_save(void)
{
    if(!probe.ready)return 0;
    char path[80],temporary[88];struct stat info;unsigned slot;
    probe.io_error=0;int ok=1;
    for(slot=1;slot<1000;slot++) {
        snprintf(path,sizeof path,"data/log/savings_%03u.txt",slot);
        if(stat(path,&info)<0){if(errno!=ENOENT){ok=0;probe.io_error=errno;}break;}
    }
    if(slot==1000){ok=0;probe.io_error=ENOSPC;}
    snprintf(temporary,sizeof temporary,"%s.tmp",path);
    FILE *out=ok ? fopen(temporary,"wb"):NULL;
    if(!out){ok=0;if(!probe.io_error)probe.io_error=errno;}
    if(out) {
        fprintf(out,"JGR_SAVINGS version=%u build=%s stage=%u profile=%s\n",JGR_GRIND_VIEW_TRIALS?5:JGR_GRIND_LOD_TRIALS?4:JGR_GRIND_FOCUS?3:JGR_GRIND_PROBE?2:1,crash_build_id(),probe.stage,JGR_GRIND_ME_CADENCE_TRIALS?"grind_me_mixed_cadence":JGR_GRIND_ME_TRIALS?"grind_me_trials":JGR_GRIND_VIEW_TRIALS?"grind_view_trials":JGR_GRIND_LOD_TRIALS?"grind_lod_trials":JGR_GRIND_HOTSPOTS?"grind_hotspots":JGR_GRIND_FOCUS?"grind_focus":JGR_GRIND_PROBE?"grind_components":"kogane");
        fprintf(out,"METHOD blocks=%u warmup=%u samples=%u live_simulation=1 ME_scheduler_unchanged=1 reverse_repeat=1 bracketed_baseline=1 io_after_test=1\n",SAVINGS_BLOCKS,SAVINGS_WARMUP,SAVINGS_SAMPLES);
        fprintf(out,"LIMITS fixed_camera_live_actors=%u visual_removal_is_upper_bound=1 ranges_are_forward_whole_bounds=1 lod_uses_existing_pairs=1 empty_far_models_may_disappear=%u no_building_LOD_generated=1 city_draw_test_retains_preparation=1 no_world_arrows_keeps_attached_arrows=1 effect_test_keeps_arrows_pickups_attached_paint=1 cpu_wall_includes_preemption_and_ME_waits=1 presentation_can_overlap_next_logic=1 no_additive_savings_assumption=1\n",!JGR_GRIND_VIEW_TRIALS,JGR_GRIND_LOD_TRIALS?0u:1u);
        if(JGR_GRIND_PROBE)fputs("GRIND_RULES sign_hide_keeps_UV_clocks=1 held_geometry_keeps_simulation_and_UV=1 lift_hide_keeps_collision=1 traffic_hide_keeps_logic=1 city_hide_keeps_occlusion=1 actor_hide_includes_actor_shadows=1 sky_hide_keeps_preparation=1 detailed_city_timers=0\n",out);
        if(JGR_GRIND_FOCUS && !JGR_GRIND_LOD_TRIALS)fputs("FOCUS_RULES viewport_shrinks_without_upscale=1 HUD_native=1 framebuffer_8888_unchanged=1 city_filter_keeps_occlusion=1 held_lift_keeps_collision=1 ME_current_pose_only=1 ME_no_render_wait=1 normal_movement_work_logged=1\n",out);
        if(JGR_GRIND_HOTSPOTS)fputs("HOTSPOT_RULES sign_groups_skip_prefetch_and_draw=1 sign_groups_keep_sector_lifecycle_and_UV=1 far_groups_keep_near_geometry=1 far_groups_keep_visibility_prep=1 normal_play_gang_sample_period=8 group_removal_is_upper_bound=1\n",out);
#if JGR_GRIND_ME_TRIALS
        fprintf(out,"ME_TRIAL_RULES pan_phase_per_block=1 anchor_eye=1 phase_matrix_check=1 pan_clip_span=%.9g unchanged_visibility=1 reuse=%u renderer_counters=bytes,queued,ready,late_passes,failed,used_sign_passes,used_lift_passes,cpu_sign_passes,cpu_lift_passes,chunks,ticks,declined_placements,reuse_hits,reuse_vertices,used_light_groups,cpu_light_groups,held_sign_passes,held_lift_passes,held_light_groups,cold_sign_passes,cold_lift_passes,cold_light_views,queued_sign_jobs,queued_lift_jobs,queued_light_jobs,comparable_lift_draws,repeated_lift_draws,lifetime_max_chunk_ticks\n",probe.pan_span,(unsigned)JGR_GRIND_PIECE_REUSE);
#if JGR_GRIND_ME_CADENCE_TRIALS
        fprintf(out,"ME_CADENCE lift_frames=1 sign_frames=3 light_frames=4 reference_frames=1 retained_xy_scale=%.6g\n",
                (double)JGR_GRIND_RETAINED_VIEW_SCALE);
#endif
#elif JGR_GRIND_VIEW_TRIALS
        fprintf(out,"VIEW_TRIAL_RULES pan_phase_per_block=1 anchor_eye=1 phase_matrix_check=1 pan_clip_span=%.9g actual_late_sky_count=1 candidate_requires_renderable_far=1 sign_distance_scale=0.5 city_distance_scale=0.5 viewport_quarters=3 viewport_upscale=0 freeze_sign_pose_and_UV=1 group_placements=21,22,29\n",probe.pan_span);
#else
        if(JGR_GRIND_LOD_TRIALS)fputs("LOD_TRIAL_RULES world_resolution_quarters=4 HUD_native=1 default_gameplay_unchanged=1 candidate_requires_renderable_far=1 sign_distance_scale=0.5 city_distance_scale=0.5 squared_threshold_scale=0.25 sign_only_keeps_city_LOD=1 city_only_keeps_sign_LOD=1 generic_scenery_LOD_unchanged=1 combined_measured_separately=1 mip_bias_offset=1 mip_bias_preserves_geometry=1 mip_bias_restored=1 removal_modes_are_ceilings=1 visual_review_required=1 moving_playtest_required=1\n",out);
#endif
        fprintf(out,"LAYOUT cpu=%u player=%u player_detail=%u render=%u props=%u city_work=%u\n",FPS_CPU_PHASES,FPS_PLAYER_PHASES,FPS_PLAYER_DETAILS,FPS_RENDER_DETAILS,FPS_PROP_PHASES,FPS_CITY_WORK);
#if JGR_GRIND_FOCUS
        fputs("FOCUS_LAYOUT us=graph,parent,AI,attached,sign_queue,sign_import work=ME_queued,ME_imported,ME_late,ME_busy,ME_unavailable,ME_vertices,CPU_vertices,CPU_bones\n",out);
#endif
        fprintf(out,"HEALTH available=%u audio=%u pedestrian_ME=%u initial_stops=%u initial_timeouts=%u initial_fallbacks=%u\n",probe.me_available,probe.audio_enabled,probe.ped_enabled,probe.stops,probe.timeouts,probe.fallbacks);
        fprintf(out,"VIEW zone=%d player=%.9g,%.9g,%.9g eye=%.9g,%.9g,%.9g clip=",probe.reference.zone,probe.reference.position[0],probe.reference.position[1],probe.reference.position[2],probe.reference.eye[0],probe.reference.eye[1],probe.reference.eye[2]);
        for(unsigned i=0;i<16;i++)fprintf(out,"%s%.9g",i?",":"",probe.reference_clip[i]);
        fputc('\n',out);
        for(unsigned i=0;i<SAVINGS_TEST_MODES;i++) {
#if JGR_GRIND_VIEW_TRIALS
            const char *kind=view_trials[i].kind;
#else
            const char *kind=i==0?"baseline":JGR_GRIND_LOD_TRIALS?(i<=4?"candidate":"ceiling"):JGR_GRIND_FOCUS?"diagnostic":JGR_GRIND_PROBE?"ceiling":i<=SAVINGS_COMBINED?"candidate":"ceiling";
#endif
            const char *name=names[mode_from_index(i)];
            if(JGR_GRIND_ME_TRIALS && !i)name=JGR_GRIND_ME_CADENCE_TRIALS?"ME_lift1_sign3_light4":"ME_signs_lifts_lights";
            fprintf(out,"MODE id=%u name=%s kind=%s\n",i,name,kind);
        }
        for(unsigned i=0;i<SAVINGS_BLOCKS;i++) {
            const SavingsBlock *b=probe.blocks+i;if(!b->frames)continue;
            fprintf(out,"BLOCK index=%u mode=%u frames=%u first=%u last=%u elapsed_us=%u ge_us=%u vblank_us=%u ticks=%u peds=%u fallbacks=%u sky_cpu=%u ped_wait_us=%u render_wait_us=%u traffic_wait_us=%u city_triangles=%u observer_us=%u observer_max_us=%u eye_drift2=%.9g clip_drift=%.9g cpu_us=",i,index_at(i),b->frames,b->first,b->last,b->elapsed,b->ge,b->vblank,b->ticks,b->peds,b->fallbacks,b->sky_cpu,b->ped_wait,b->render_wait,b->traffic_wait,b->city_triangles,b->observer,b->observer_max,b->eye_drift2,b->clip_drift);
            values(out,b->cpu,FPS_CPU_PHASES);fputs(" player_us=",out);values(out,b->player,FPS_PLAYER_PHASES);
            fputs(" player_detail_us=",out);values(out,b->detail,FPS_PLAYER_DETAILS);
            fputs(" render_us=",out);values(out,b->render,FPS_RENDER_DETAILS);
            fputs(" props_us=",out);values(out,b->props,FPS_PROP_PHASES);fputs(" city_work=",out);values(out,b->work,FPS_CITY_WORK);
            fprintf(out," sign_triangles=%u house_frames=%u city_frames=%u city_clock_reads=%u geometry=",b->sign_triangles,b->house_frames,b->city_frames,b->city_reads);values(out,b->geometry,FPS_GEOMETRY_GROUPS);
            fputs(" cpu_samples_us=",out);values(out,b->cpu_samples,b->frames);
#if JGR_GRIND_VIEW_TRIALS
            fprintf(out," late_sky_frames=%u",b->late_sky_frames);
#if JGR_GRIND_ME_TRIALS
            fputs(" grind_render=",out);values(out,b->grind_render,GRIND_RENDER_COUNTERS);
#endif
#endif
#if JGR_GRIND_FOCUS
            fputs(" focus_us=",out);values(out,b->focus.us,GRIND_TIMES);
            fputs(" focus_work=",out);values(out,b->focus.work,GRIND_COUNTERS);
#endif
            fputs(" elapsed_samples_us=",out);values(out,b->elapsed_samples,b->frames);fputc('\n',out);
        }
        /* These local deltas are evidence, not a confidence claim. The host
           report checks both repeats and neighboring baseline instability. */
        for(unsigned i=1;i+1<SAVINGS_BLOCKS;i+=2) {
            const SavingsBlock *a=probe.blocks+i-1,*b=probe.blocks+i,*c=probe.blocks+i+1;
            if(a->frames!=SAVINGS_SAMPLES || b->frames!=SAVINGS_SAMPLES || c->frames!=SAVINGS_SAMPLES)continue;
            fprintf(out,"PAIR block=%u mode=%u cpu_saved_ms=%.6f baseline_drift_ms=%.6f baseline_cpu_ms=%.6f test_cpu_ms=%.6f\n",i,index_at(i),.5*(cpu_ms(a)+cpu_ms(c))-cpu_ms(b),fabs(cpu_ms(a)-cpu_ms(c)),.5*(cpu_ms(a)+cpu_ms(c)),cpu_ms(b));
        }
        fprintf(out,"END complete=%u error=%u completed_blocks=%u errors=0_complete,1_cancelled,2_view_moved,3_ME_changed,4_gameplay_changed,5_bad_sample\n",!probe.error && probe.at==SAVINGS_BLOCKS,probe.error,probe.at);
        if(fflush(out) || ferror(out)){ok=0;probe.io_error=errno;}
        if(fclose(out)){ok=0;probe.io_error=errno;}
        if(ok && rename(temporary,path)){ok=0;probe.io_error=errno;}
        char cwd[256];const char *drive=getcwd(cwd,sizeof cwd) && !strncmp(cwd,"ef0:",4) ? "ef0:":"ms0:";
        if(ok && sceIoSync(drive,0)<0){ok=0;probe.io_error=EIO;}
    }
    probe.slot=slot;probe.saved=ok?1:2;probe.ready=0;return ok;
}
void savings_probe_status(char *out,unsigned bytes)
{
#if JGR_GRIND_VIEW_TRIALS
    if(probe.running)snprintf(out,bytes,"TEST %u/%u  %s",probe.at+1,SAVINGS_BLOCKS,view_trials[index_at(probe.at)].label);
#else
    if(probe.running)snprintf(out,bytes,"TEST %u/%u %s",probe.at+1,SAVINGS_BLOCKS,names[mode_at(probe.at)]);
#endif
    else if(probe.requested)snprintf(out,bytes,"TEST STARTING - HOLD STILL");
    else if(probe.saved==2)snprintf(out,bytes,"TEST WRITE FAILED (%d) - TRIANGLE RETRIES",probe.io_error);
    else if(probe.saved)snprintf(out,bytes,"TEST %03u %s - TRIANGLE: AGAIN",probe.slot,
        probe.error==2?"MOVED / SAVED":probe.error==3?"ME OFF/CHANGED / SAVED":
        probe.error==4?"GAMEPLAY CHANGED / SAVED":probe.error==5?"BAD SAMPLE / SAVED":
        probe.error?"STOPPED / SAVED":"SAVED");
    else if(JGR_GRIND_VIEW_TRIALS)snprintf(out,bytes,"TRIANGLE: COMPARE THIS VIEW");
    else if(JGR_GRIND_LOD_TRIALS)snprintf(out,bytes,"TRIANGLE: GRIND LOD TEST (%u BLOCKS) - HOLD STILL",SAVINGS_BLOCKS);
    else snprintf(out,bytes,"TRIANGLE: %s TEST (~2 MIN)",JGR_GRIND_HOTSPOTS?"GRIND SIGN/FAR":JGR_GRIND_FOCUS?"GRIND GPU/CPU/ME":JGR_GRIND_PROBE?"GRIND COMPONENT":"KOGANE SAVINGS");
}
#endif
