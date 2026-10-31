/* City-only timing lives at the caller's two GFX_STAGE boundaries, not at
   Stage ownership: moving props reuse the city bank outside those scopes. */
static CityProfiler city_profiler;
static unsigned city_plan_before[6];
static StageCityProfile city_record;
static StageProfile city_work_before;
static const Stage *city_owner;
static unsigned city_enabled,city_span,city_draw_completed;
static int city_detail_enabled=!JGR_CITY_PLAN;
static int city_sample_frame;
void stage_city_profile_detail(int enabled){city_detail_enabled=!!enabled;}
void stage_city_profile_sample(int enabled){city_sample_frame=!!enabled;}
static unsigned city_calibration_steps,city_calibration_us;
#if JGR_DIAGNOSTICS || (JGR_CITY_TIMING && JGR_FPS_LOGGING && !JGR_DEVICE_SETUP)
#define CITY_TIMING_COMPILED 1
#else
#define CITY_TIMING_COMPILED 0
#endif
#if JGR_CITY_HYPOTHESES
static unsigned city_filter;
#endif

static unsigned city_clock(void)
{
#ifdef JGR_TEST_CITY_CLOCK
    return JGR_TEST_CITY_CLOCK();
#elif defined(__PSP__) && CITY_TIMING_COMPILED
    return sceKernelGetSystemTimeLow();
#else
    return 0;
#endif
}
static void city_frame_begin(void)
{
    city_profile_reset(&city_profiler,city_enabled);
    memset(&city_record,0,sizeof city_record);
    city_record.calibration_steps=city_calibration_steps;
    city_record.calibration_us=city_calibration_us;
    city_owner=NULL;city_draw_completed=0;city_sample_frame=0;
}
/* Empty transitions measure clock/accounting cost on the running machine.
   Keep the minimum of five trials to limit scheduling contamination. This
   is a calibration, not an exact deduction from measured frame times. The
   on/off renderer benchmark measures the wider instrumentation overhead. */
static void __attribute__((noinline)) city_calibrate(void)
{
    CityProfiler scratch;unsigned best=~0u;
    for(unsigned trial=0;trial<5;trial++) {
        city_profile_reset(&scratch,1);
        city_profile_open(&scratch,0,city_clock());
        for(unsigned i=0;i<1024;i++)
            city_profile_switch(&scratch,(i&1) ? CITY_SETUP:CITY_MATERIAL,city_clock());
        city_profile_close(&scratch,city_clock());
        if(scratch.timing.prepare_us<best)best=scratch.timing.prepare_us;
    }
    city_calibration_steps=1025; /* transitions/end after the initial stamp */
    city_calibration_us=best;
}
void stage_city_profile_mode(int enabled)
{
#if JGR_CITY_HYPOTHESES
    city_filter=0;
#endif
    city_enabled=CITY_TIMING_COMPILED && !!enabled;
    if(city_enabled && !city_calibration_steps)city_calibrate();
    city_frame_begin();
}
#if JGR_CITY_HYPOTHESES
void stage_city_profile_select(unsigned mode)
{
    stage_city_profile_mode(mode==64 || mode==128);
    city_filter=mode;
}
#endif
void stage_city_profile_begin(const Stage *s,unsigned span)
{
    if(!city_enabled)return;
    if(!s || span>1 || city_owner){city_profiler.timing.errors++;return;}
    city_owner=s;city_span=span;city_draw_completed=0;
    city_work_before=profile;
    stage_city_plan_totals(city_plan_before);
    city_profile_open(&city_profiler,span,city_clock());
    geometry_probe_phase(city_profiler.phase);
}
void stage_city_profile_end(void)
{
    if(!city_enabled)return;
    if(!city_owner){city_profiler.timing.errors++;return;}
    geometry_probe_phase(CITY_INACTIVE);
    city_profile_close(&city_profiler,city_clock());
    unsigned plans[6];stage_city_plan_totals(plans);
    for(unsigned i=0;i<6;i++)city_record.plan_work[i]+=plans[i]-city_plan_before[i];
    geometry_probe_timing(&city_profiler.timing);
    /* Unsigned field deltas preserve the existing non-resetting counters.
       memcpy avoids aliasing a struct through an unsigned pointer. */
    for(unsigned i=0;i<sizeof(StageProfile);i+=sizeof(unsigned)) {
        unsigned before,after,total;
        memcpy(&before,(const unsigned char *)&city_work_before+i,sizeof before);
        memcpy(&after,(const unsigned char *)&profile+i,sizeof after);
        memcpy(&total,(const unsigned char *)&city_record.work+i,sizeof total);
        total+=after-before;memcpy((unsigned char *)&city_record.work+i,&total,sizeof total);
    }
    if(city_span==1 && city_draw_completed) {
        city_record.drawn_objects+=city_owner->drawn_obj;
        city_record.drawn_batches+=city_owner->drawn_batches;
        city_record.drawn_triangles+=city_owner->drawn_tris;
        city_record.texture_switches+=city_owner->texswitch;
        geometry_probe_work(city_record.work.tested_triangles,city_record.work.classified_vertices,
            city_record.work.clipped_vertices,city_record.drawn_batches);
    }
    city_owner=NULL;
}
void stage_city_profile_get(StageCityProfile *out)
{
    *out=city_record;out->timing=city_profiler.timing;
    if(city_owner)out->timing.errors++; /* caller requested an incomplete span */
}
#if CITY_TIMING_COMPILED
typedef struct {unsigned previous;} CityScope;
static inline CityScope city_scope_begin(const Stage *s,unsigned phase)
{
    CityScope scope={CITY_INACTIVE};
    int detail=city_detail_enabled || city_sample_frame;
#if JGR_CITY_CHAIN_PROBE
    if(ge_schedule_hotspot_active && !city_span)detail=1;
#endif
    if(!detail || !city_owner || (s && s!=city_owner))return scope;
#if JGR_CITY_HYPOTHESES
    phase=city_profile_filtered_phase(city_filter,city_span,phase);
#endif
    scope.previous=city_profiler.phase;
    if(scope.previous!=phase){geometry_probe_phase(phase);city_profile_switch(&city_profiler,phase,city_clock());}
    return scope;
}
static inline void city_scope_end(CityScope *scope)
{
    if(scope->previous!=CITY_INACTIVE && city_owner && city_profiler.phase!=scope->previous)
        {geometry_probe_phase(scope->previous);city_profile_switch(&city_profiler,scope->previous,city_clock());}
}
/* GCC cleanup closes every early return while preserving the parent's
   bucket. Same-phase nesting is free of clock reads. No per-triangle hooks. */
#define CITY_SCOPE(stage,phase) CityScope city_scope __attribute__((cleanup(city_scope_end)))=city_scope_begin(stage,phase)
#else
#define CITY_SCOPE(stage,phase) ((void)0)
#endif
