#include "fps_profile.h"
#include "grind_frame_cost.h"
#include <string.h>
#include "ge_schedule_probe.h"
#include "savings_probe.h"
#if JGR_GE_SCHEDULE_PROBE
#include <pspkernel.h>
#endif
#if JGR_FPS_LOGGING
typedef struct {
    unsigned stage,wait_us,render_wait_us,jobs,fallbacks,cpu_us[FPS_CPU_PHASES];
    unsigned sky_drawn,sky_cpu,ped_drawn,city_triangles,grind_sign_triangles;
    unsigned geometry_triangles[FPS_GEOMETRY_GROUPS];
    unsigned player_us[FPS_PLAYER_PHASES],player_ticks,player_tick_valid;
    unsigned player_detail_us[FPS_PLAYER_DETAILS],player_detail_calls[FPS_PLAYER_DETAILS];
    unsigned render_detail_us[FPS_RENDER_DETAILS],render_detail_calls[FPS_RENDER_DETAILS];
    unsigned house_sampled,house_profiled;
    unsigned city_work[FPS_CITY_WORK];
    unsigned city_span_us[2],city_clock_reads,city_profile_frames,city_profile_errors;
#if JGR_CITY_MOVEMENT_SAMPLES
    unsigned city_sampled,city_sample_clip[16];
#endif
    unsigned prop_us[FPS_PROP_PHASES];
    unsigned traffic_wait_us,traffic_jobs,traffic_fallbacks,traffic_detail_fallbacks,traffic_late,traffic_prefetched,traffic_invalidated;
    FpsProfileScene scene;
} FpsProfileFrame;
#if JGR_GRIND_FRAME_COST
#include "grind_frame_cost.inc"
#endif
#include "grind_work.inc"
static struct {
    FpsProfileTotal total[FPS_PROFILE_STAGES];
    FpsProfileWindow windows[FPS_PROFILE_WINDOWS],current;
    FpsProfileWindow slow[FPS_PROFILE_SLOW_WINDOWS];
    FpsProfileFrame frame,pending;
    uint32_t previous_time;
    unsigned previous_stage,serial;
    unsigned phase,phase_active;uint32_t phase_time;
    unsigned player_phase,player_epoch;uint32_t player_time;
    unsigned player_detail;
    unsigned render_detail;
    unsigned prop_phase;
    unsigned house_cadence;
} profile;
typedef char FpsProfileBudget[(sizeof profile+64<=FPS_PROFILE_BYTES)?1:-1];
#if JGR_CITY_MOVEMENT_SAMPLES
static struct {
    FpsCitySample recent[FPS_CITY_SAMPLE_RECENT],slow[FPS_CITY_SAMPLE_SLOW];
    unsigned count,cadence;
} city_samples;
typedef char FpsCitySampleBudget[(sizeof city_samples+64<=FPS_CITY_SAMPLE_BYTES)?1:-1];
int fps_profile_city_sample_begin(int eligible,const float clip[16])
{
    profile.frame.city_sampled=0;
    if(!eligible || !clip || !profile.frame.stage || !profile.phase_active)return 0;
#if JGR_GE_SCHEDULE_PROBE
    if(ge_schedule_running())return 0;
#endif
    if(savings_probe_active())return 0;
    if(++city_samples.cadence<FPS_CITY_SAMPLE_PERIOD)return 0;
    city_samples.cadence=0;
    memcpy(profile.frame.city_sample_clip,clip,sizeof profile.frame.city_sample_clip);
    return profile.frame.city_sampled=1;
}
static void city_sample_present(const FpsProfileFrame *f,unsigned elapsed,unsigned ge,unsigned vblank)
{
    if(!f->city_sampled || f->city_profile_frames!=1 || f->city_profile_errors ||
       f->city_span_us[0]>f->cpu_us[FPS_CPU_CITY_PREP] ||
       f->city_span_us[1]>f->cpu_us[FPS_CPU_DRAW+GFX_STAGE])return;
    FpsCitySample sample={.serial=++city_samples.count,.stage=f->stage,.scene=f->scene,
        .elapsed_us=elapsed,.player_us=f->cpu_us[LOGIC_PLAYER],.prepare_us=f->city_span_us[0],
        .draw_us=f->city_span_us[1],.ge_us=ge,.vblank_us=vblank,.clock_reads=f->city_clock_reads};
    for(unsigned i=0;i<FPS_CPU_PHASES;i++)sample.cpu_us+=f->cpu_us[i];
    memcpy(sample.phase_us,f->render_detail_us+FPS_RENDER_CITY_BASE,sizeof sample.phase_us);
    memcpy(sample.phase_calls,f->render_detail_calls+FPS_RENDER_CITY_BASE,sizeof sample.phase_calls);
    memcpy(sample.work,f->city_work,sizeof sample.work);
    memcpy(sample.clip,f->city_sample_clip,sizeof sample.clip);
    city_samples.recent[(sample.serial-1)%FPS_CITY_SAMPLE_RECENT]=sample;
    for(unsigned i=0;i<FPS_CITY_SAMPLE_SLOW;i++)
        if(sample.prepare_us+sample.draw_us>city_samples.slow[i].prepare_us+city_samples.slow[i].draw_us) {
            for(unsigned j=FPS_CITY_SAMPLE_SLOW-1;j>i;j--)city_samples.slow[j]=city_samples.slow[j-1];
            city_samples.slow[i]=sample;break;
        }
}
unsigned fps_profile_city_sample_count(void){return city_samples.count;}
int fps_profile_city_sample(unsigned serial,FpsCitySample *out)
{
    if(!serial || serial>city_samples.count || city_samples.count-serial>=FPS_CITY_SAMPLE_RECENT)return 0;
    *out=city_samples.recent[(serial-1)%FPS_CITY_SAMPLE_RECENT];return 1;
}
int fps_profile_city_sample_slow(unsigned index,FpsCitySample *out)
{
    if(index>=FPS_CITY_SAMPLE_SLOW || !city_samples.slow[index].serial)return 0;
    *out=city_samples.slow[index];return 1;
}
#endif
#if JGR_GRIND_FRAME_COST
void frame_cost_shadow_end(unsigned phase,unsigned start)
{interval_cost.shadow[phase]+=sceKernelGetSystemTimeLow()-start;}
#endif
static void seal(void)
{
    if(!profile.current.total.frames)return;
    profile.current.serial=++profile.serial;
    profile.windows[(profile.serial-1)%FPS_PROFILE_WINDOWS]=profile.current;
    /* Keep complete slow windows even after the recent ring wraps. Partial
       pause/exit windows cannot displace a representative 60-frame sample. */
    if(profile.current.total.frames==60)for(unsigned i=0;i<FPS_PROFILE_SLOW_WINDOWS;i++) {
        if(profile.current.total.elapsed_us>profile.slow[i].total.elapsed_us) {
            for(unsigned k=FPS_PROFILE_SLOW_WINDOWS-1;k>i;k--)profile.slow[k]=profile.slow[k-1];
            profile.slow[i]=profile.current;break;
        }
    }
    profile.current=(FpsProfileWindow){0};
}
void fps_profile_break(void)
{
    frame_cost_break();grind_work_seal();seal();profile.previous_stage=0;
    profile.frame=profile.pending=(FpsProfileFrame){0};
    profile.phase_active=0;
    profile.player_epoch++;
}
void fps_profile_frame_begin(uint32_t now)
{
    grind_work_begin();profile.frame=(FpsProfileFrame){0};profile.phase=FPS_CPU_LOGIC+LOGIC_OTHER;
    profile.phase_time=now;profile.phase_active=1;
    profile.player_detail=FPS_PLAYER_DETAILS;
    profile.render_detail=FPS_RENDER_DETAILS;
    profile.frame.house_sampled=!(profile.house_cadence++%FPS_HOUSE_SAMPLE_PERIOD);
    profile.player_epoch++;
}
int fps_profile_player_active(void)
{return profile.phase_active && profile.phase==FPS_CPU_LOGIC+LOGIC_PLAYER;}
int fps_profile_player_detail_active(unsigned detail)
{
    unsigned parent=detail<FPS_DETAIL_CAMERA_BODY ? FPS_PLAYER_REMAINDER:FPS_PLAYER_CAMERA;
    return detail<FPS_PLAYER_DETAILS && fps_profile_player_active() && profile.player_phase==parent;
}
static void player_account(uint32_t now)
{
    profile.frame.player_us[profile.player_phase]+=now-profile.player_time;
#if JGR_GRIND_FRAME_COST
    interval_cost.player[profile.player_phase]+=now-profile.player_time;
#endif
    if(fps_profile_player_detail_active(profile.player_detail))
        profile.frame.player_detail_us[profile.player_detail]+=now-profile.player_time;
    profile.player_time=now;
}
static void phase_account(uint32_t now)
{
    unsigned elapsed=now-profile.phase_time;
    profile.frame.cpu_us[profile.phase]+=elapsed;
#if JGR_GRIND_FRAME_COST
    interval_cost.cpu[profile.phase]+=elapsed;
    if(profile.phase==FPS_CPU_DRAW+GFX_PROPS)interval_cost.props[profile.prop_phase]+=elapsed;
#endif
    if(profile.phase==FPS_CPU_DRAW+GFX_PROPS)
        profile.frame.prop_us[profile.prop_phase]+=elapsed;
    if(fps_profile_render_detail_active(profile.render_detail))
        profile.frame.render_detail_us[profile.render_detail]+=elapsed;
    profile.phase_time=now;
}
void fps_profile_stop(uint32_t now)
{
    if(fps_profile_player_active())player_account(now);
    if(profile.phase_active)phase_account(now);
    profile.phase_active=0;
    profile.player_epoch++;
}
void fps_profile_phase(unsigned phase,uint32_t now)
{
    fps_profile_stop(now);
    if(phase>=FPS_CPU_PHASES)return;
    profile.phase=phase;profile.phase_time=now;profile.phase_active=1;
    profile.player_phase=FPS_PLAYER_REMAINDER;profile.player_time=now;
    profile.player_detail=FPS_PLAYER_DETAILS;
    profile.render_detail=FPS_RENDER_DETAILS;
    profile.prop_phase=FPS_PROP_REMAINDER;
}
int fps_profile_render_detail_active(unsigned detail)
{
    if(!profile.phase_active)return 0;
    if(detail<FPS_RENDER_CITY_BASE)return profile.phase==FPS_CPU_DRAW+GFX_EFFECTS;
    return detail>=FPS_RENDER_HOUSE_BASE && detail<FPS_RENDER_DETAILS && profile.frame.house_sampled &&
        profile.phase==FPS_CPU_DRAW+GFX_PROPS &&
        (profile.prop_phase==FPS_PROP_KOGANE_HOUSE || profile.prop_phase==FPS_PROP_GRIND_SIGNS);
}
FpsPlayerScope fps_profile_render_detail_enter(unsigned detail,uint32_t now)
{
    if(!fps_profile_render_detail_active(detail))return (FpsPlayerScope){0};
    FpsPlayerScope scope={profile.render_detail,profile.player_epoch};
    phase_account(now);profile.render_detail=detail;profile.frame.render_detail_calls[detail]++;
    if(detail>=FPS_RENDER_HOUSE_BASE)profile.frame.house_profiled=1;
    return scope;
}
void fps_profile_render_detail_leave(const FpsPlayerScope *scope,uint32_t now)
{
    if(!scope->epoch || scope->epoch!=profile.player_epoch || !profile.phase_active)return;
    phase_account(now);profile.render_detail=scope->previous;
}
void fps_profile_city_detail(const CityTiming *timing,const unsigned work[FPS_CITY_WORK])
{
    if(!profile.phase_active || profile.phase!=FPS_CPU_DRAW+GFX_STAGE || !timing || !timing->enabled)return;
    uint64_t sum=0;for(unsigned i=0;i<CITY_PHASE_COUNT;i++)sum+=timing->phase_us[i];
    if(profile.frame.city_profile_frames || timing->errors || timing->prepare_spans!=1 || timing->draw_spans!=1 ||
       sum!=(uint64_t)timing->prepare_us+timing->draw_us) {
        profile.frame.city_profile_errors++;return;
    }
    profile.frame.city_profile_frames=1;profile.frame.city_clock_reads=timing->clock_reads;
    profile.frame.city_span_us[0]=timing->prepare_us;profile.frame.city_span_us[1]=timing->draw_us;
    for(unsigned i=0;i<CITY_PHASE_COUNT;i++) {
        profile.frame.render_detail_us[FPS_RENDER_CITY_BASE+i]=timing->phase_us[i];
        profile.frame.render_detail_calls[FPS_RENDER_CITY_BASE+i]=timing->phase_calls[i];
    }
    for(unsigned i=0;i<FPS_CITY_WORK;i++)profile.frame.city_work[i]=work[i];
}
void fps_profile_prop_phase(unsigned phase,uint32_t now)
{
    if(!profile.phase_active || profile.phase!=FPS_CPU_DRAW+GFX_PROPS || phase>=FPS_PROP_PHASES)return;
    phase_account(now);profile.prop_phase=phase;
}
FpsPlayerScope fps_profile_player_enter(unsigned phase,uint32_t now)
{
    if(!fps_profile_player_active() || phase>=FPS_PLAYER_PHASES)return (FpsPlayerScope){0};
    FpsPlayerScope scope={profile.player_phase,profile.player_epoch};
    player_account(now);profile.player_phase=phase;return scope;
}
void fps_profile_player_leave(const FpsPlayerScope *scope,uint32_t now)
{
    if(!scope->epoch || scope->epoch!=profile.player_epoch || !fps_profile_player_active())return;
    player_account(now);profile.player_phase=scope->previous;
}
FpsPlayerScope fps_profile_player_detail_enter(unsigned detail,uint32_t now)
{
    if(!fps_profile_player_detail_active(detail))return (FpsPlayerScope){0};
    FpsPlayerScope scope={profile.player_detail,profile.player_epoch};
    player_account(now);profile.player_detail=detail;profile.frame.player_detail_calls[detail]++;
    return scope;
}
void fps_profile_player_detail_leave(const FpsPlayerScope *scope,uint32_t now)
{
    if(!scope->epoch || scope->epoch!=profile.player_epoch || !fps_profile_player_active())return;
    player_account(now);profile.player_detail=scope->previous;
}
void fps_profile_player_ticks(unsigned ticks)
{
    if(!fps_profile_player_active())return;
    profile.frame.player_ticks+=ticks;profile.frame.player_tick_valid=1;
}
void fps_profile_scene(const FpsProfileScene *scene,unsigned pedestrians,unsigned city_triangles,unsigned sky_drawn,unsigned sky_cpu)
{
    profile.frame.scene=*scene;profile.frame.ped_drawn=pedestrians;profile.frame.city_triangles=city_triangles;
    profile.frame.sky_drawn=sky_drawn;profile.frame.sky_cpu=sky_cpu;
}
void fps_profile_grind_triangles(unsigned submitted)
{profile.frame.grind_sign_triangles+=submitted;}
void fps_profile_geometry(unsigned group,unsigned submitted)
{if(group<FPS_GEOMETRY_GROUPS)profile.frame.geometry_triangles[group]+=submitted;}
void fps_profile_gameplay(unsigned stage,int active)
{
    if(!active || !stage || stage>=FPS_PROFILE_STAGES){fps_profile_break();return;}
    profile.frame.stage=stage;
}
void fps_profile_work(unsigned wait,unsigned render_wait,unsigned jobs,unsigned fallbacks)
{
    profile.frame.wait_us=wait;profile.frame.render_wait_us=render_wait;
    profile.frame.jobs=jobs;profile.frame.fallbacks=fallbacks;
}
void fps_profile_submit(void)
{grind_work_submit(profile.frame.scene.frame);profile.pending=profile.frame;profile.frame=(FpsProfileFrame){0};profile.phase_active=0;}
void fps_profile_traffic(unsigned wait,unsigned jobs,unsigned fallbacks,unsigned details,unsigned late,unsigned prefetched,unsigned invalidated)
{
    if(!fps_profile_player_active())return;
    FpsProfileFrame *f=&profile.frame;
    f->traffic_wait_us+=wait;f->traffic_jobs+=jobs;f->traffic_fallbacks+=fallbacks;f->traffic_detail_fallbacks+=details;
    f->traffic_late+=late;f->traffic_prefetched+=prefetched;f->traffic_invalidated+=invalidated;
}
static void add(FpsProfileTotal *t,unsigned elapsed,unsigned ge,unsigned vblank,const FpsProfileFrame *f)
{
    t->frames++;t->elapsed_us+=elapsed;t->ge_us+=ge;t->vblank_us+=vblank;
    t->ped_wait_us+=f->wait_us;t->render_wait_us+=f->render_wait_us;
    t->ped_jobs+=f->jobs;t->ped_fallbacks+=f->fallbacks;
    t->traffic_wait_us+=f->traffic_wait_us;t->traffic_jobs+=f->traffic_jobs;t->traffic_fallbacks+=f->traffic_fallbacks;
    t->traffic_detail_fallbacks+=f->traffic_detail_fallbacks;
    t->traffic_late+=f->traffic_late;t->traffic_prefetched+=f->traffic_prefetched;t->traffic_invalidated+=f->traffic_invalidated;
    for(unsigned i=0;i<FPS_CPU_PHASES;i++)t->cpu_us[i]+=f->cpu_us[i];
    for(unsigned i=0;i<FPS_PLAYER_PHASES;i++)t->player_us[i]+=f->player_us[i];
    for(unsigned i=0;i<FPS_PLAYER_DETAILS;i++) {
        t->player_detail_us[i]+=f->player_detail_us[i];
        t->player_detail_calls[i]+=f->player_detail_calls[i];
    }
    for(unsigned i=0;i<FPS_RENDER_DETAILS;i++) {
        t->render_detail_us[i]+=f->render_detail_us[i];
        t->render_detail_calls[i]+=f->render_detail_calls[i];
    }
    t->house_profile_frames+=f->house_profiled;
    for(unsigned i=0;i<FPS_CITY_WORK;i++)t->city_work[i]+=f->city_work[i];
    for(unsigned i=0;i<2;i++)t->city_span_us[i]+=f->city_span_us[i];
    t->city_clock_reads+=f->city_clock_reads;t->city_profile_frames+=f->city_profile_frames;
    t->city_profile_errors+=f->city_profile_errors;
    for(unsigned i=0;i<FPS_PROP_PHASES;i++)t->prop_us[i]+=f->prop_us[i];
    if(f->player_tick_valid) {
        t->player_ticks+=f->player_ticks;t->player_tick_frames++;
        t->player_zero_tick_frames+=f->player_ticks==0;t->player_multi_tick_frames+=f->player_ticks>1;
        if(f->player_ticks>t->player_max_ticks)t->player_max_ticks=f->player_ticks;
    }
    t->sky_drawn+=f->sky_drawn;t->sky_cpu+=f->sky_cpu;
    t->ped_drawn+=f->ped_drawn;t->city_triangles+=f->city_triangles;
    t->grind_sign_triangles+=f->grind_sign_triangles;
    for(unsigned i=0;i<FPS_GEOMETRY_GROUPS;i++)t->geometry_triangles[i]+=f->geometry_triangles[i];
    if(elapsed>t->worst_us)t->worst_us=elapsed;
    t->over_50ms+=elapsed>50000u;t->over_100ms+=elapsed>100000u;
}
int fps_profile_pending(FpsProfileTotal *out)
{
    *out=(FpsProfileTotal){0};
    if(!profile.pending.stage)return 0;
    add(out,0,0,0,&profile.pending);return 1;
}
void fps_profile_present(uint32_t now,unsigned ge,unsigned vblank)
{
    const FpsProfileFrame *f=&profile.pending;
    unsigned elapsed=now-profile.previous_time;
#if JGR_GRIND_FRAME_COST
    /* Resource growth can force an early fence inside a logic phase. Split the
       open timer at that fence and resume it after presentation. */
    if(profile.phase_active){
        unsigned before_fence=now-ge-vblank;
        if(fps_profile_player_active()){player_account(before_fence);profile.player_time=now;}
        phase_account(before_fence);profile.phase_time=now;
    }
#endif
    grind_work_present(f,f->stage==profile.previous_stage ? elapsed:0,ge,vblank,savings_probe_owns_frame(f->scene.frame));
#if JGR_GRIND_FRAME_COST
    frame_cost_boundary();
#endif
    if(f->stage && f->stage==profile.previous_stage && elapsed) {
#if JGR_SAVINGS_PROBE
        if(savings_probe_owns_frame(f->scene.frame)) {
            FpsProfileTotal sample={0};add(&sample,elapsed,ge,vblank,f);
            savings_probe_sample(&sample,&f->scene);seal();
        } else
#endif
#if JGR_GE_SCHEDULE_PROBE
        if(ge_schedule_running()) {
            unsigned observer_started=sceKernelGetSystemTimeLow();
            FpsProfileTotal sample={0};add(&sample,elapsed,ge,vblank,f);
            ge_schedule_sample(&sample,&f->scene,observer_started);
            seal(); /* Never mix alternate schedules into normal-play FPS. */
        } else
#endif
        {
#if JGR_CITY_MOVEMENT_SAMPLES
            city_sample_present(f,elapsed,ge,vblank);
#endif
            add(profile.total,elapsed,ge,vblank,f);
            add(profile.total+f->stage,elapsed,ge,vblank,f);
            profile.current.stage=f->stage;
            if(elapsed>profile.current.total.worst_us)profile.current.worst_scene=f->scene;
            add(&profile.current.total,elapsed,ge,vblank,f);
            if(profile.current.total.frames==60)seal();
        }
    } else seal();
    profile.previous_time=now;profile.previous_stage=f->stage;
    profile.pending=(FpsProfileFrame){0};
}
void fps_profile_total(unsigned stage,FpsProfileTotal *out)
{*out=stage<FPS_PROFILE_STAGES ? profile.total[stage]:(FpsProfileTotal){0};}
unsigned fps_profile_window_count(void){return profile.serial;}
int fps_profile_window(unsigned serial,FpsProfileWindow *out)
{
    if(!serial || serial>profile.serial || profile.serial-serial>=FPS_PROFILE_WINDOWS)return 0;
    *out=profile.windows[(serial-1)%FPS_PROFILE_WINDOWS];return 1;
}
int fps_profile_slow_window(unsigned index,FpsProfileWindow *out)
{
    if(index>=FPS_PROFILE_SLOW_WINDOWS || !profile.slow[index].serial)return 0;
    *out=profile.slow[index];return 1;
}
#elif JGR_FPS_SUMMARY
/* One timestamp arrives from presentation. No per-phase clocks, 60-frame
   sealing, sample sorting, heap queries, formatting or I/O in these calls.
   Submitted ownership is separate from the next frame's overlapping logic. */
static struct {
    FpsFrameSummary total[FPS_PROFILE_STAGES+1];
    FpsFrameSummary grind[2];
    unsigned within_34ms[2];
    uint32_t previous_time;
    unsigned frame_stage,pending_stage,previous_stage;
    unsigned char frame_zone,pending_zone,previous_zone;
} summary;
typedef char FpsSummaryBudget[(sizeof summary<=256u+sizeof(FpsFrameSummary))?1:-1];
void fps_profile_frame_begin(uint32_t now)
{(void)now;summary.frame_stage=summary.frame_zone=0;}
void fps_profile_break(void)
{
    summary.frame_stage=summary.pending_stage=summary.previous_stage=0;
    summary.frame_zone=summary.pending_zone=summary.previous_zone=0;
}
void fps_profile_gameplay(unsigned stage,int active)
{
    if(!active || !stage || stage>=FPS_PROFILE_STAGES){fps_profile_break();return;}
    summary.frame_stage=stage;
}
void fps_profile_title_logo(void)
{summary.frame_stage=FPS_SUMMARY_TITLE_LOGO;}
static unsigned grind_zone_slot(unsigned zone){return zone==59 ? 1u:zone==64 ? 2u:0u;}
void fps_profile_grind_zone(int zone)
{summary.frame_zone=summary.frame_stage==6 ? grind_zone_slot((unsigned)zone):0;}
void fps_profile_submit(void)
{
    summary.pending_stage=summary.frame_stage;summary.frame_stage=0;
    summary.pending_zone=summary.frame_zone;summary.frame_zone=0;
}
static void summary_add(FpsFrameSummary *s,unsigned elapsed)
{
    s->frames++;s->elapsed_us+=elapsed;
    if(elapsed>s->worst_us)s->worst_us=elapsed;
    s->over_50ms+=elapsed>50000u;s->over_100ms+=elapsed>100000u;
}
void fps_profile_present(uint32_t now,unsigned ge,unsigned vblank)
{
    (void)ge;(void)vblank;
    unsigned stage=summary.pending_stage,elapsed=now-summary.previous_time;
    if(stage && stage==summary.previous_stage && elapsed) {
        summary_add(summary.total+stage,elapsed);
        if(stage!=FPS_SUMMARY_TITLE_LOGO)summary_add(summary.total,elapsed);
        unsigned zone=summary.pending_zone;
        if(zone && zone==summary.previous_zone) {
            summary_add(&summary.grind[zone-1],elapsed);
            summary.within_34ms[zone-1]+=elapsed<=34000u;
        }
    }
    summary.previous_time=now;summary.previous_stage=stage;summary.pending_stage=0;
    summary.previous_zone=summary.pending_zone;summary.pending_zone=0;
}
void fps_profile_summary(unsigned stage,FpsFrameSummary *out)
{*out=stage<=FPS_SUMMARY_TITLE_LOGO ? summary.total[stage]:(FpsFrameSummary){0};}
unsigned fps_profile_zone_summary(unsigned zone,FpsFrameSummary *out)
{
    unsigned slot=grind_zone_slot(zone);
    *out=slot ? summary.grind[slot-1]:(FpsFrameSummary){0};
    return slot ? summary.within_34ms[slot-1]:0;
}
#endif
