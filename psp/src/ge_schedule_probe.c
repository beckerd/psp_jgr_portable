#include "ge_schedule_probe.h"
#if JGR_GE_SCHEDULE_PROBE
#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <pspge.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "ge_writeback.h"
#include "crash.h"
#include "me.h"
#include "audio.h"
#if JGR_WORKLOAD_PROBE
#include "charanim.h"
#include "pathplayer_profile.h"
#include "stage.h"
#if JGR_WORLD_RES_PROBE
#include "gfx.h"
#endif
#if JGR_CITY_PLAN_PROBE
#define SCHEDULE_BLOCKS (JGR_ARROW_COMPARE_PROBE ? 10u:JGR_CITY_CHAIN_PROBE && !JGR_CITY_PARTIAL_PROBE ? 5u:6u)
#if JGR_CITY_REPLAY_PROBE
#define SCHEDULE_PREFIX "jgr_cityreplay"
#elif (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
#define SCHEDULE_PREFIX "jgr_cityprep"
#elif JGR_ARROW_COMPARE_PROBE
#define SCHEDULE_PREFIX "jgr_arrowcompare"
#elif JGR_ARROW_CENTER_PROBE
#define SCHEDULE_PREFIX "jgr_arrowcenter"
#elif JGR_ARROW_EARLY_PROBE
#define SCHEDULE_PREFIX "jgr_arrowearly"
#elif JGR_VEHICLE_NEAR_PROBE
#define SCHEDULE_PREFIX "jgr_vehiclenear"
#elif JGR_PROP_BOUNDS_PROBE
#define SCHEDULE_PREFIX "jgr_propbounds"
#elif JGR_MATERIAL_CLASSIFY_PROBE
#define SCHEDULE_PREFIX "jgr_materialclip"
#elif JGR_STATIC_PROP_PROBE
#define SCHEDULE_PREFIX "jgr_staticprops"
#elif JGR_CITY_PARTIAL_PROBE
#define SCHEDULE_PREFIX "jgr_citypartial"
#elif JGR_CITY_CHAIN_PROBE
#define SCHEDULE_PREFIX "jgr_citychain"
#elif JGR_WORLD_RES_PROBE
#define SCHEDULE_PREFIX "jgr_resolution"
#elif JGR_CITY_MATERIAL_PROBE
#define SCHEDULE_PREFIX "jgr_material"
#elif JGR_CITY_MESH_REDUCE
#define SCHEDULE_PREFIX "jgr_citymesh"
#else
#define SCHEDULE_PREFIX "jgr_cityplan"
#endif
#if JGR_CITY_REPLAY_PROBE
static const unsigned order[SCHEDULE_BLOCKS]={16,32,33,33,32,16};
#elif (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
static const unsigned order[SCHEDULE_BLOCKS]={16,30,31,31,30,16};
#elif JGR_ARROW_COMPARE_PROBE
static const unsigned order[SCHEDULE_BLOCKS]={16,25,26,28,29,29,28,26,25,16};
#elif JGR_ARROW_CENTER_PROBE
static const unsigned order[SCHEDULE_BLOCKS]={16,27,28,28,27,16};
#elif JGR_ARROW_EARLY_PROBE
static const unsigned order[SCHEDULE_BLOCKS]={16,25,26,26,25,16};
#elif JGR_VEHICLE_NEAR_PROBE
static const unsigned order[SCHEDULE_BLOCKS]={16,23,24,24,23,16};
#elif JGR_PROP_BOUNDS_PROBE
static const unsigned order[SCHEDULE_BLOCKS]={16,21,22,22,21,16};
#elif JGR_MATERIAL_CLASSIFY_PROBE
static const unsigned order[SCHEDULE_BLOCKS]={16,19,20,20,19,16};
#elif JGR_STATIC_PROP_PROBE
static const unsigned order[SCHEDULE_BLOCKS]={16,18,17,17,18,16};
#elif JGR_CITY_PARTIAL_PROBE
static const unsigned order[SCHEDULE_BLOCKS]={16,10,15,15,10,16};
#elif JGR_CITY_CHAIN_PROBE
static const unsigned order[SCHEDULE_BLOCKS]={10,13,13,10,14};
#elif JGR_WORLD_RES_PROBE
static const unsigned order[SCHEDULE_BLOCKS]={10,11,12,12,11,10};
#elif JGR_CITY_MATERIAL_PROBE
static const unsigned order[SCHEDULE_BLOCKS]={8,9,10,10,9,8};
#else
static const unsigned order[SCHEDULE_BLOCKS]={0,7,8,8,7,0};
#endif
#else
#define SCHEDULE_BLOCKS 14u
#define SCHEDULE_PREFIX "jgr_workload"
static const unsigned order[SCHEDULE_BLOCKS]={0,1,2,3,4,5,6,6,5,4,3,2,1,0};
#endif
static const char *const workload_names[WORKLOAD_MODES]={
#if JGR_CITY_MESH_REDUCE
    "mesh_base","player_strips","city_direct","no_player","no_city","strips_direct","timers","mesh_plan","mesh_plan_strips","small_palette","material_order","world75","world50","city_chain","hotspots","partial","NORMAL","retained","prop_ref","REF","FAST","REF","BOUNDS","REF","NEAR","REF","EARLY","REF","CACHE","BOTH","REF","REUSE","REF","REPLAY"};
#else
    "baseline","player_strips","city_direct","no_player","no_city","strips_direct","timers","city_plan","plan_strips","small_palette","material_order","world75","world50","city_chain","hotspots","partial","NORMAL","retained","prop_ref","REF","FAST","REF","BOUNDS","REF","NEAR","REF","EARLY","REF","CACHE","BOTH","REF","REUSE","REF","REPLAY"};
#endif
static unsigned workload_mode=WORKLOAD_BASELINE,workload_city;
unsigned ge_schedule_workload(void){return workload_mode;}
void ge_schedule_city_scope(int active){workload_city=!!active;}
int ge_schedule_city_direct(void)
{return workload_city && (workload_mode==WORKLOAD_CITY_DIRECT || workload_mode==WORKLOAD_STRIPS_DIRECT);}
#else
#define SCHEDULE_BLOCKS 6u
#define SCHEDULE_PREFIX "jgr_schedule"
static const unsigned order[SCHEDULE_BLOCKS]={GE_CITY_STREAMED,GE_CITY_WHOLE,GE_CITY_CHUNKS,
    GE_CITY_CHUNKS,GE_CITY_WHOLE,GE_CITY_STREAMED};
#endif
#define SCHEDULE_WARMUP (JGR_CITY_PLAN_PROBE ? 60u:20u)
#define SCHEDULE_SAMPLES 60u
typedef struct {
    unsigned frames,first_frame,last_frame,worst_us,ticks,pedestrians,fallbacks,publications;
    unsigned gpu_start_busy,gpu_end_busy,gpu_start_stalled,gpu_end_stalled,gpu_missing;
    unsigned observer_max_us;
    uint64_t elapsed_us,ge_us,vblank_us,observer_us;
    uint64_t cpu_us[FPS_CPU_PHASES],player_us[FPS_PLAYER_PHASES];
    uint64_t render_us[FPS_RENDER_DETAILS],work[FPS_CITY_BASE_WORK];
    FpsProfileScene scene;
    float clip[16],eye_drift2,forward_drift2;
#if JGR_WORKLOAD_PROBE
    uint64_t mesh[4];unsigned over_budget,over_50ms;
#if (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
    uint64_t prep[6];
#if JGR_CITY_REPLAY_PROBE
    uint64_t replay[8];
#endif
#endif
#if JGR_PROP_WORK_PROBE
    uint64_t prop_work[12];
#endif
#if JGR_ARROW_CENTER_PROBE || JGR_ARROW_COMPARE_PROBE || (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
    uint64_t centers[6];
#endif
#if JGR_ARROW_EARLY_PROBE || JGR_ARROW_COMPARE_PROBE || (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
    uint64_t arrows[6];
#endif
#if JGR_STATIC_PROP_PROBE
    uint64_t resident[6];
#endif
#if JGR_MATERIAL_CLASSIFY_PROBE
    uint64_t classify[6];
#endif
#if JGR_PROP_BOUNDS_PROBE || JGR_MATERIAL_CLASSIFY_PROBE || JGR_VEHICLE_NEAR_PROBE || JGR_ARROW_EARLY_PROBE || JGR_ARROW_CENTER_PROBE || JGR_ARROW_COMPARE_PROBE || (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
    uint64_t props[FPS_PROP_PHASES];
#endif
#if JGR_PROP_BOUNDS_PROBE || JGR_ARROW_COMPARE_PROBE || (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
    uint64_t bounds[6];
#endif
#if JGR_VEHICLE_NEAR_PROBE
    uint64_t contacts[12];
#endif
#if JGR_CITY_PLAN_PROBE
    uint64_t plan[6];
#if JGR_CITY_CHAIN_PROBE
    uint64_t chain[6];
#endif
#if JGR_CITY_MATERIAL_PROBE || JGR_WORLD_RES_PROBE || JGR_CITY_CHAIN_PROBE
    uint64_t material[6];
#endif
#if JGR_WORLD_RES_PROBE
    uint64_t resolution[3];
#endif
#endif
#endif
} ScheduleBlock;
static struct {
    ScheduleBlock block[SCHEDULE_BLOCKS];
    unsigned requested,running,ready,saved,slot,at,age,error,stage;
    unsigned scene_frame,pending_frame,pending_mode,write_before,write_after;
    unsigned reference_valid,health_stops,health_timeouts,health_fallbacks;
    int gpu_start,gpu_end,pending_gpu_start,pending_gpu_end;
    float clip[16],reference_clip[16];FpsProfileScene reference;
#if JGR_WORKLOAD_PROBE
    unsigned mesh_before[4],pending_mesh[4];
#if (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
    unsigned prep_before[6],pending_prep[6];
#if JGR_CITY_REPLAY_PROBE
    unsigned replay_before[8],pending_replay[8];
#endif
#endif
#if JGR_PROP_WORK_PROBE
    unsigned prop_work_before[12],pending_prop_work[12];
#endif
#if JGR_ARROW_CENTER_PROBE || JGR_ARROW_COMPARE_PROBE || (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
    unsigned centers_before[6],pending_centers[6];
#endif
#if JGR_ARROW_EARLY_PROBE || JGR_ARROW_COMPARE_PROBE || (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
    unsigned arrows_before[6],pending_arrows[6];
#endif
#if JGR_STATIC_PROP_PROBE
    unsigned resident_before[6],pending_resident[6];
#endif
#if JGR_MATERIAL_CLASSIFY_PROBE
    unsigned classify_before[6],pending_classify[6];
#endif
#if JGR_PROP_BOUNDS_PROBE || JGR_ARROW_COMPARE_PROBE || (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
    unsigned bounds_before[6],pending_bounds[6];
#endif
#if JGR_VEHICLE_NEAR_PROBE
    unsigned contacts_before[12],pending_contacts[12],contact_logic_mode,pending_contact_mode;
#endif
#if JGR_CITY_PLAN_PROBE
    unsigned plan_before[6],pending_plan[6];
#if JGR_CITY_CHAIN_PROBE
    unsigned chain_before[6],pending_chain[6];
#endif
#if JGR_CITY_MATERIAL_PROBE || JGR_WORLD_RES_PROBE || JGR_CITY_CHAIN_PROBE
    unsigned material_before[6],pending_material[6];
#endif
#if JGR_WORLD_RES_PROBE
    unsigned pending_resolution[3];
#endif
#endif
#endif
} schedule;
typedef char ScheduleBudget[(sizeof schedule+sizeof order<=GE_SCHEDULE_PROBE_BYTES)?1:-1];

#if JGR_CITY_CHAIN_PROBE
/* One eighth of draw entries per frame, rotating the sampling position.
   The table leases the retired chain words; no second profiling arena. */
typedef struct {unsigned key,visits,samples,us,max_us,triangles,mask,publications;} CityHotspot;
static CityHotspot *hotspots;
static unsigned hotspot_seen,hotspot_lost,hotspot_frames,hotspot_ordinal;
unsigned ge_schedule_hotspot_active;
GeCityBatchSample ge_schedule_batch_begin(unsigned key,unsigned mask,unsigned triangles)
{
    GeCityBatchSample none={0};if(!ge_schedule_hotspot_active || !hotspots)return none;
    unsigned slot=((key+1)*2654435761u)>>23,tries;
    hotspot_seen++;
    for(tries=0;tries<16;tries++,slot=(slot+1)&511u)
        if(!hotspots[slot].key || hotspots[slot].key==key+1)break;
    unsigned sample=(hotspot_ordinal++ + schedule.scene_frame)&7u;
    if(tries==16){hotspot_lost++;return none;}
    CityHotspot *h=hotspots+slot;h->key=key+1;h->visits++;h->triangles+=triangles;h->mask|=mask;
    if(sample)return none;
    unsigned writes[3];ge_writeback_totals(writes);
    return (GeCityBatchSample){slot+1,sceKernelGetSystemTimeLow(),writes[0]};
}
void ge_schedule_batch_end(const GeCityBatchSample *sample)
{
    if(!sample->slot || !hotspots)return;
    unsigned elapsed=sceKernelGetSystemTimeLow()-sample->stamp,writes[3];ge_writeback_totals(writes);
    CityHotspot *h=hotspots+sample->slot-1;
    h->samples++;h->us+=elapsed;h->publications+=writes[0]-sample->writes;
    if(elapsed>h->max_us)h->max_us=elapsed;
}
#endif

int ge_schedule_running(void){return schedule.running;}
static int health(int initial)
{
    MeProfile m;AudioMeProfile a;me_profile_snapshot(&m);audio_me_profile_read(&a);
    if(initial){schedule.health_stops=m.stops;schedule.health_timeouts=a.timeouts;schedule.health_fallbacks=a.fallbacks;}
    return m.available && a.enabled && m.stops==schedule.health_stops &&
        a.timeouts==schedule.health_timeouts && a.fallbacks==schedule.health_fallbacks;
}
static void restore_workload(void)
{
    ge_writeback_city_mode(GE_CITY_CHUNKS);
#if JGR_WORKLOAD_PROBE
    chars_player_mesh_mode(1);stage_city_profile_detail(!JGR_CITY_PLAN_PROBE);
#if (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
    stage_prepare_reuse_mode(JGR_CITY_PREP_REUSE);
#if JGR_CITY_REPLAY_PROBE
    stage_replay_mode(JGR_CITY_REPLAY);
#endif
#endif
#if JGR_ARROW_CENTER_PROBE || JGR_ARROW_COMPARE_PROBE || (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
    chars_arrow_center_mode(JGR_ARROW_CENTER);
#endif
#if JGR_ARROW_EARLY_PROBE || JGR_ARROW_COMPARE_PROBE || (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
    chars_arrow_early_mode(JGR_ARROW_EARLY);
#endif
#if JGR_STATIC_PROP_PROBE
    chars_static_props_mode(JGR_STATIC_PROPS);
#endif
#if JGR_MATERIAL_CLASSIFY_PROBE
    chars_material_classify_mode(JGR_MATERIAL_CLASSIFY);
#endif
#if JGR_PROP_BOUNDS_PROBE || JGR_ARROW_COMPARE_PROBE || (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
    chars_prop_bounds_mode(JGR_PROP_BOUNDS);
#endif
#if JGR_VEHICLE_NEAR_PROBE
    pathplayer_near_mode(JGR_VEHICLE_NEAR);
#endif
#if JGR_CITY_PLAN_PROBE
    stage_city_plan_mode(1);
#if JGR_CITY_CHAIN_PROBE
    stage_chain_mode(JGR_CITY_CHAIN);
#if JGR_CITY_PARTIAL_PROBE
    stage_partial_mode(JGR_CITY_PARTIAL);
#endif
#endif
#if JGR_WORLD_RES_PROBE
    gfx_world_resolution(JGR_WORLD_RESOLUTION);
#endif
#if JGR_CITY_MATERIAL_PROBE || JGR_WORLD_RES_PROBE || JGR_CITY_CHAIN_PROBE
    stage_material_order_mode(JGR_CITY_MATERIAL_ORDER);stage_palette_mode(JGR_CITY_PALETTE_TRIM);
#endif
#endif
#endif
}
static void finish(unsigned error)
{
#if JGR_CITY_CHAIN_PROBE
    ge_schedule_hotspot_active=0;
#endif
    schedule.error=error;schedule.requested=schedule.running=0;schedule.ready=1;
#if JGR_WORKLOAD_PROBE
    workload_mode=WORKLOAD_BASELINE;workload_city=0;
#endif
    restore_workload();
}
void ge_schedule_request(void)
{
    if(schedule.requested || schedule.running || schedule.ready)return;
#if JGR_CITY_CHAIN_PROBE
    hotspots=NULL;hotspot_seen=hotspot_lost=hotspot_frames=hotspot_ordinal=0;ge_schedule_hotspot_active=0;
#endif
    memset(&schedule,0,sizeof schedule);schedule.requested=1;
}
void ge_schedule_cancel(void)
{if(schedule.requested || schedule.running)finish(1);}
void ge_schedule_logic_begin(void)
{
    schedule.gpu_start=schedule.gpu_end=-1;
#if JGR_VEHICLE_NEAR_PROBE
    if(schedule.requested || schedule.running) {
        schedule.contact_logic_mode=order[schedule.at];
        pathplayer_near_mode(schedule.contact_logic_mode==WORKLOAD_NORMAL ? JGR_VEHICLE_NEAR:
                            schedule.contact_logic_mode==WORKLOAD_VEHICLE_NEAR);
        pathplayer_totals(schedule.contacts_before);
    }
#endif
}
void ge_schedule_player_gpu(unsigned ending,int status)
{
    if(!schedule.running)return;
    if(ending)schedule.gpu_end=status;
    else if(schedule.gpu_start<0)schedule.gpu_start=status;
}
void ge_schedule_scene(unsigned frame,unsigned stage,int eligible,const float clip[16])
{
    if(!schedule.running && !schedule.requested)return;
    if(!eligible || (schedule.stage && schedule.stage!=stage)){finish(1);return;}
    if(schedule.requested) {
        if(!health(1)){finish(3);return;}
        schedule.requested=0;schedule.running=1;schedule.stage=stage;
    }
    schedule.scene_frame=frame;memcpy(schedule.clip,clip,sizeof schedule.clip);
#if JGR_WORKLOAD_PROBE
    workload_mode=order[schedule.at];
    int normal=JGR_CITY_PARTIAL_PROBE && workload_mode==WORKLOAD_NORMAL;
    if(normal)restore_workload();
    if(!normal){chars_player_mesh_mode(workload_mode==WORKLOAD_PLAYER_STRIPS || workload_mode==WORKLOAD_STRIPS_DIRECT || workload_mode>=WORKLOAD_PLAN_STRIPS);}
    if(!normal){stage_city_profile_detail(workload_mode==WORKLOAD_TIMERS);}
    chars_player_mesh_totals(schedule.mesh_before);
#if (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
    if(!normal && !JGR_CITY_REPLAY_PROBE)stage_prepare_reuse_mode(workload_mode==WORKLOAD_CITY_PREP_REUSE);
    stage_prepare_reuse_totals(schedule.prep_before);
#if JGR_CITY_REPLAY_PROBE
    if(!normal)stage_replay_mode(workload_mode==WORKLOAD_CITY_REPLAY);
    stage_replay_totals(schedule.replay_before);
#endif
#endif
#if JGR_PROP_WORK_PROBE
    chars_prop_work_totals(schedule.prop_work_before);
#endif
#if JGR_ARROW_CENTER_PROBE || JGR_ARROW_COMPARE_PROBE || (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
    if(!normal && !(JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE))chars_arrow_center_mode(workload_mode==WORKLOAD_ARROW_CENTER || workload_mode==WORKLOAD_ARROW_BOTH);
    chars_arrow_center_totals(schedule.centers_before);
#endif
#if JGR_ARROW_EARLY_PROBE || JGR_ARROW_COMPARE_PROBE || (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
    if(!normal && !(JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE))chars_arrow_early_mode(workload_mode==WORKLOAD_ARROW_EARLY || workload_mode==WORKLOAD_ARROW_BOTH);
    chars_arrow_early_totals(schedule.arrows_before);
#endif
#if JGR_PROP_BOUNDS_PROBE || JGR_ARROW_COMPARE_PROBE || (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
    if(JGR_PROP_BOUNDS_PROBE && !normal)chars_prop_bounds_mode(workload_mode==WORKLOAD_PROP_BOUNDS);
    chars_prop_bounds_totals(schedule.bounds_before);
#endif
#if JGR_MATERIAL_CLASSIFY_PROBE
    if(!normal)chars_material_classify_mode(workload_mode==WORKLOAD_MATERIAL_CLASSIFY);
    chars_material_classify_totals(schedule.classify_before);
#endif
#if JGR_STATIC_PROP_PROBE
    if(!normal)chars_static_props_mode(workload_mode==WORKLOAD_STATIC_PROPS);
    chars_static_props_totals(schedule.resident_before);
#endif
#if JGR_CITY_PLAN_PROBE
    if(!normal){stage_city_plan_mode(workload_mode==WORKLOAD_CITY_PLAN || workload_mode>=WORKLOAD_PLAN_STRIPS);}
    stage_city_plan_totals(schedule.plan_before);
#if JGR_CITY_CHAIN_PROBE
#if JGR_CITY_PARTIAL_PROBE
    if(!normal){stage_chain_mode(0);stage_partial_mode((JGR_STATIC_PROP_PROBE || JGR_MATERIAL_CLASSIFY_PROBE || JGR_PROP_BOUNDS_PROBE || JGR_VEHICLE_NEAR_PROBE || JGR_ARROW_EARLY_PROBE || JGR_ARROW_CENTER_PROBE || JGR_ARROW_COMPARE_PROBE || (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)) ? JGR_CITY_PARTIAL:workload_mode==WORKLOAD_CITY_PARTIAL);}
    stage_partial_totals(schedule.chain_before);
#else
    if(!normal){stage_chain_mode(workload_mode==WORKLOAD_CITY_CHAIN);}
    stage_chain_totals(schedule.chain_before);
#endif
    ge_schedule_hotspot_active=workload_mode==WORKLOAD_CITY_HOTSPOTS && schedule.age>=SCHEDULE_WARMUP;
    if(workload_mode==WORKLOAD_CITY_HOTSPOTS && !hotspots) {
        unsigned bytes=0;hotspots=stage_chain_probe_memory(&bytes);
        if(!hotspots || bytes<512*sizeof *hotspots){finish(5);return;}
        memset(hotspots,0,512*sizeof *hotspots);
    }
    if(ge_schedule_hotspot_active){hotspot_frames++;hotspot_ordinal=0;}
#endif
#if JGR_WORLD_RES_PROBE
    if(!normal){gfx_world_resolution(workload_mode==WORKLOAD_WORLD_50 ? 2:workload_mode==WORKLOAD_WORLD_75 ? 3:4);}
#endif
#if JGR_CITY_MATERIAL_PROBE || JGR_WORLD_RES_PROBE || JGR_CITY_CHAIN_PROBE
    if(!normal){stage_material_order_mode(workload_mode>=WORKLOAD_MATERIAL_ORDER);}
    if(!normal){stage_palette_mode(workload_mode>=WORKLOAD_SMALL_PALETTE);}
    stage_material_order_totals(schedule.material_before);stage_palette_totals(schedule.material_before+4);
#endif
#endif
    ge_writeback_city_mode(GE_CITY_CHUNKS);
#else
    ge_writeback_city_mode(order[schedule.at]);
#endif
}
void ge_schedule_submit(void)
{
    if(!schedule.running)return;
    schedule.pending_frame=schedule.scene_frame;schedule.pending_mode=order[schedule.at];
    schedule.pending_gpu_start=schedule.gpu_start;schedule.pending_gpu_end=schedule.gpu_end;
    unsigned writes[3];ge_writeback_totals(writes);schedule.write_after=writes[0];
#if JGR_WORKLOAD_PROBE
#if JGR_VEHICLE_NEAR_PROBE
    unsigned contacts[12];pathplayer_totals(contacts);
    for(unsigned i=0;i<12;i++)schedule.pending_contacts[i]=contacts[i]-schedule.contacts_before[i];
    schedule.pending_contact_mode=schedule.contact_logic_mode;
#endif
#if (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
#if JGR_CITY_REPLAY_PROBE
    unsigned replay[8];stage_replay_totals(replay);
    for(unsigned i=0;i<8;i++)schedule.pending_replay[i]=replay[i]-schedule.replay_before[i];
#endif
    unsigned prep[6];stage_prepare_reuse_totals(prep);
    for(unsigned i=0;i<6;i++)schedule.pending_prep[i]=prep[i]-schedule.prep_before[i];
#endif
    unsigned after[4];chars_player_mesh_totals(after);
    for(unsigned i=0;i<4;i++)schedule.pending_mesh[i]=after[i]-schedule.mesh_before[i];
#if JGR_PROP_WORK_PROBE
    unsigned prop_work[12];chars_prop_work_totals(prop_work);
    for(unsigned i=0;i<12;i++)schedule.pending_prop_work[i]=prop_work[i]-schedule.prop_work_before[i];
#endif
#if JGR_ARROW_CENTER_PROBE || JGR_ARROW_COMPARE_PROBE || (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
    unsigned centers[6];chars_arrow_center_totals(centers);
    for(unsigned i=0;i<6;i++)schedule.pending_centers[i]=centers[i]-schedule.centers_before[i];
#endif
#if JGR_ARROW_EARLY_PROBE || JGR_ARROW_COMPARE_PROBE || (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
    unsigned arrows[6];chars_arrow_early_totals(arrows);
    for(unsigned i=0;i<6;i++)schedule.pending_arrows[i]=arrows[i]-schedule.arrows_before[i];
#endif
#if JGR_PROP_BOUNDS_PROBE || JGR_ARROW_COMPARE_PROBE || (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
    unsigned bounds[6];chars_prop_bounds_totals(bounds);
    for(unsigned i=0;i<6;i++)schedule.pending_bounds[i]=bounds[i]-schedule.bounds_before[i];
#endif
#if JGR_MATERIAL_CLASSIFY_PROBE
    unsigned classify[6];chars_material_classify_totals(classify);
    for(unsigned i=0;i<6;i++)schedule.pending_classify[i]=classify[i]-schedule.classify_before[i];
#endif
#if JGR_STATIC_PROP_PROBE
    unsigned resident[6];chars_static_props_totals(resident);
    for(unsigned i=0;i<6;i++)schedule.pending_resident[i]=resident[i]-schedule.resident_before[i];
#endif
#if JGR_CITY_PLAN_PROBE
#if JGR_CITY_CHAIN_PROBE
    unsigned chain[6];
#if JGR_CITY_PARTIAL_PROBE
    stage_partial_totals(chain);
#else
    stage_chain_totals(chain);
#endif
    for(unsigned i=0;i<6;i++)schedule.pending_chain[i]=chain[i]-schedule.chain_before[i];
#endif
    unsigned plan[6];stage_city_plan_totals(plan);
    for(unsigned i=0;i<6;i++)schedule.pending_plan[i]=plan[i]-schedule.plan_before[i];
#if JGR_WORLD_RES_PROBE
    unsigned size[2];gfx_world_dimensions(size);
    schedule.pending_resolution[0]=size[0]*size[1];
    schedule.pending_resolution[1]=size[0]<SCR_W ? (size[0]+1)*(size[1]+1)*2:0;
    schedule.pending_resolution[2]=size[0]<SCR_W;
#endif
#if JGR_CITY_MATERIAL_PROBE || JGR_WORLD_RES_PROBE || JGR_CITY_CHAIN_PROBE
    unsigned material[6];stage_material_order_totals(material);stage_palette_totals(material+4);
    for(unsigned i=0;i<6;i++)schedule.pending_material[i]=material[i]-schedule.material_before[i];
#endif
#endif
#endif
}
/* Called at presentation, using the submitted frame's disjoint CPU scopes.
   Warmup excludes policy transitions, including the next-logic overlap.
   GPU polls are observations only: no finish fence or hardware counters. */
void ge_schedule_sample(const FpsProfileTotal *f,const FpsProfileScene *scene,unsigned observer_started)
{
    if(!schedule.running || scene->frame!=schedule.pending_frame || schedule.pending_mode!=order[schedule.at])return;
    if(++schedule.age<=SCHEDULE_WARMUP){schedule.write_before=schedule.write_after;return;}
    ScheduleBlock *b=schedule.block+schedule.at;
    if(f->frames!=1 || f->city_profile_frames!=1 || f->city_profile_errors){finish(4);return;}
    if(!schedule.reference_valid){schedule.reference=*scene;memcpy(schedule.reference_clip,schedule.clip,sizeof schedule.clip);schedule.reference_valid=1;}
    float eye2=0;
    for(unsigned k=0;k<3;k++){float d=scene->eye[k]-schedule.reference.eye[k];eye2+=d*d;}
    float dx=scene->forward_x-schedule.reference.forward_x,dz=scene->forward_z-schedule.reference.forward_z;
    float forward2=dx*dx+dz*dz;
    float view2=0;for(unsigned k=12;k<15;k++){float d=schedule.clip[k]-schedule.reference_clip[k];view2+=d*d;}
    if(view2>forward2)forward2=view2; /* include pitch, not just horizontal facing */
    if(eye2>b->eye_drift2)b->eye_drift2=eye2;
    if(forward2>b->forward_drift2)b->forward_drift2=forward2;
    /* Four units and roughly one degree of horizontal direction drift.
       Do not silently compare a new view if the player moves/is bumped. */
    if(eye2>16.f || forward2>.0004f){finish(2);return;}
    if(!b->frames){b->first_frame=scene->frame;b->scene=*scene;memcpy(b->clip,schedule.clip,sizeof b->clip);}
#if JGR_VEHICLE_NEAR_PROBE
    /* Logic can precede presentation of the previous frame. A mode change
       may straddle the first warmup frame, never a measured sample. */
    if(schedule.pending_contact_mode!=schedule.pending_mode){finish(6);return;}
#endif
    b->frames++;b->last_frame=scene->frame;
    b->elapsed_us+=f->elapsed_us;b->ge_us+=f->ge_us;b->vblank_us+=f->vblank_us;
    if(f->worst_us>b->worst_us)b->worst_us=f->worst_us;
    b->ticks+=f->player_ticks;b->pedestrians+=f->ped_drawn;b->fallbacks+=f->ped_fallbacks;
    b->publications+=schedule.write_after-schedule.write_before;schedule.write_before=schedule.write_after;
    for(unsigned i=0;i<FPS_CPU_PHASES;i++)b->cpu_us[i]+=f->cpu_us[i];
    for(unsigned i=0;i<FPS_PLAYER_PHASES;i++)b->player_us[i]+=f->player_us[i];
    for(unsigned i=0;i<FPS_RENDER_DETAILS;i++)b->render_us[i]+=f->render_detail_us[i];
    for(unsigned i=0;i<FPS_CITY_BASE_WORK;i++)b->work[i]+=f->city_work[i];
#if JGR_WORKLOAD_PROBE
    for(unsigned i=0;i<4;i++)b->mesh[i]+=schedule.pending_mesh[i];
#if (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
    for(unsigned i=0;i<6;i++)b->prep[i]+=schedule.pending_prep[i];
#if JGR_CITY_REPLAY_PROBE
    for(unsigned i=0;i<8;i++)b->replay[i]+=schedule.pending_replay[i];
#endif
#endif
#if JGR_PROP_WORK_PROBE
    for(unsigned i=0;i<12;i++)b->prop_work[i]+=schedule.pending_prop_work[i];
#endif
#if JGR_ARROW_CENTER_PROBE || JGR_ARROW_COMPARE_PROBE || (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
    for(unsigned i=0;i<6;i++)b->centers[i]+=schedule.pending_centers[i];
#endif
#if JGR_ARROW_EARLY_PROBE || JGR_ARROW_COMPARE_PROBE || (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
    for(unsigned i=0;i<6;i++)b->arrows[i]+=schedule.pending_arrows[i];
#endif
#if JGR_VEHICLE_NEAR_PROBE
    for(unsigned i=0;i<12;i++)b->contacts[i]+=schedule.pending_contacts[i];
#endif
#if JGR_MATERIAL_CLASSIFY_PROBE
    for(unsigned i=0;i<6;i++)b->classify[i]+=schedule.pending_classify[i];
#endif
#if JGR_PROP_BOUNDS_PROBE || JGR_ARROW_COMPARE_PROBE || (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
    for(unsigned i=0;i<6;i++)b->bounds[i]+=schedule.pending_bounds[i];
#endif
#if JGR_PROP_BOUNDS_PROBE || JGR_MATERIAL_CLASSIFY_PROBE || JGR_VEHICLE_NEAR_PROBE || JGR_ARROW_EARLY_PROBE || JGR_ARROW_CENTER_PROBE || JGR_ARROW_COMPARE_PROBE || (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
    for(unsigned i=0;i<FPS_PROP_PHASES;i++)b->props[i]+=f->prop_us[i];
#endif
#if JGR_STATIC_PROP_PROBE
    for(unsigned i=0;i<6;i++)b->resident[i]+=schedule.pending_resident[i];
#endif
#if JGR_CITY_PLAN_PROBE
    for(unsigned i=0;i<6;i++)b->plan[i]+=schedule.pending_plan[i];
#if JGR_CITY_CHAIN_PROBE
    for(unsigned i=0;i<6;i++)b->chain[i]+=schedule.pending_chain[i];
#endif
#if JGR_WORLD_RES_PROBE
    for(unsigned i=0;i<3;i++)b->resolution[i]+=schedule.pending_resolution[i];
#endif
#if JGR_CITY_MATERIAL_PROBE || JGR_WORLD_RES_PROBE || JGR_CITY_CHAIN_PROBE
    for(unsigned i=0;i<6;i++)b->material[i]+=schedule.pending_material[i];
#endif
#endif
    uint64_t cpu=0;for(unsigned i=0;i<FPS_CPU_PHASES;i++)cpu+=f->cpu_us[i];
    b->over_budget+=cpu>33367;b->over_50ms+=f->elapsed_us>50050;
#endif
    b->gpu_start_busy+=schedule.pending_gpu_start==PSP_GE_LIST_DRAWING_DONE;
    b->gpu_end_busy+=schedule.pending_gpu_end==PSP_GE_LIST_DRAWING_DONE;
    b->gpu_start_stalled+=schedule.pending_gpu_start==PSP_GE_LIST_STALL_REACHED;
    b->gpu_end_stalled+=schedule.pending_gpu_end==PSP_GE_LIST_STALL_REACHED;
    b->gpu_missing+=schedule.pending_gpu_start<0 || schedule.pending_gpu_end<0;
    if(b->frames==SCHEDULE_SAMPLES) {
        if(!health(0)){finish(3);return;}
        schedule.age=0;
        if(++schedule.at==SCHEDULE_BLOCKS)finish(0);
    }
    unsigned cost=sceKernelGetSystemTimeLow()-observer_started;b->observer_us+=cost;
    if(cost>b->observer_max_us)b->observer_max_us=cost;
}
int ge_schedule_ready(void){return schedule.ready;}
static void values(FILE *out,const uint64_t *v,unsigned count)
{for(unsigned i=0;i<count;i++)fprintf(out,"%s%llu",i ? ",":"",(unsigned long long)v[i]);}
int ge_schedule_save(void)
{
    if(!schedule.ready)return 0;
    char path[48];SceIoStat stat;unsigned slot;
    for(slot=1;slot<1000;slot++){snprintf(path,sizeof path,SCHEDULE_PREFIX "_%03u.txt",slot);if(sceIoGetstat(path,&stat)<0)break;}
    FILE *out=slot<1000 ? fopen(path,"wb"):NULL;int ok=out!=NULL;
    if(out) {
#if JGR_WORKLOAD_PROBE
#if JGR_CITY_PLAN_PROBE
#if JGR_CITY_CHAIN_PROBE
#if JGR_CITY_PARTIAL_PROBE
#if JGR_CITY_REPLAY_PROBE
        fprintf(out,"JGR_CITY_REPLAY version=1 build=%s stage=%u mesh_reduced=%u\n",crash_build_id(),schedule.stage,JGR_CITY_MESH_REDUCE);
        fputs("METHOD order=16,32,33,33,32,16 warmup=60 samples=60 simulation=live ME=unchanged io_after_measurement=1\n",out);
        fputs("MODES 16=normal_replay 32=ordinary_city_draw 33=retained_city_commands\n",out);
        fputs("LIMITS native_resolution_all_modes=1 preparation_reuse_all_modes=1 partial_plans_all_modes=1 arrow_early_all_modes=1 arrow_center_all_modes=1 replay=lookups,hits,captures,rejected_captures,compiled_bytes,avoided_entries,avoided_triangle_tests,avoided_clipping_candidates cached_geometry_unchanged=1 cpu_classification_counters_zero_on_hit=1\n",out);
#elif (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
        fprintf(out,"JGR_CITY_PREP version=1 build=%s stage=%u mesh_reduced=%u\n",crash_build_id(),schedule.stage,JGR_CITY_MESH_REDUCE);
        fputs("METHOD order=16,30,31,31,30,16 warmup=60 samples=60 simulation=live ME=unchanged publication=chunks64 io_after_measurement=1\n",out);
        fputs("MODES 16=normal_reuse 30=full_preparation 31=exact_preparation_reuse\n",out);
        fprintf(out,"LIMITS native_resolution_all_modes=1 partial_plans_all_modes=1 prop_bounds_all_modes=%u vehicle_near_all_modes=%u arrow_early_all_modes=%u arrow_center_all_modes=%u default_prepare_reuse=%u prep=requests,hits,builds,invalidations,reused_visible_objects,reused_draw_entries arrows=queries,rejected,fallback,plane_tests,avoided_billboard_dots,avoided_pose_matrices centers=queries,hits,computed,view_changes,fallback,evictions prop_work=scopes,pose_built,pose_reused,vertex_hits,vertex_misses,skinned_vertices,clip_batches,clip_input_triangles,clip_output_triangles,draws,pose_us,clip_us bounds=queries,rejected,unknown,plane_tests,rejected_source_vertices,rejected_source_triangles prop_us=remainder,placed,traffic,doors_barriers,other_scenery,combat\n",JGR_PROP_BOUNDS,JGR_VEHICLE_NEAR,JGR_ARROW_EARLY,JGR_ARROW_CENTER,JGR_CITY_PREP_REUSE);
#elif JGR_ARROW_COMPARE_PROBE
        fprintf(out,"JGR_ARROW_COMPARE version=1 build=%s stage=%u mesh_reduced=%u\n",crash_build_id(),schedule.stage,JGR_CITY_MESH_REDUCE);
        fputs("METHOD order=16,25,26,28,29,29,28,26,25,16 warmup=60 samples=60 simulation=live ME=unchanged publication=chunks64 io_after_measurement=1\n",out);
        fputs("MODES 16=normal_both 25=arrow_reference 26=early_only 28=cache_only 29=early_and_cache\n",out);
        fprintf(out,"LIMITS native_resolution_all_modes=1 partial_plans_all_modes=1 prop_bounds_all_modes=%u vehicle_near_all_modes=%u default_arrow_early=%u default_arrow_center=%u arrows=queries,rejected,fallback,plane_tests,avoided_billboard_dots,avoided_pose_matrices centers=queries,hits,computed,view_changes,fallback,evictions prop_work=scopes,pose_built,pose_reused,vertex_hits,vertex_misses,skinned_vertices,clip_batches,clip_input_triangles,clip_output_triangles,draws,pose_us,clip_us bounds=queries,rejected,unknown,plane_tests,rejected_source_vertices,rejected_source_triangles prop_us=remainder,placed,traffic,doors_barriers,other_scenery,combat\n",JGR_PROP_BOUNDS,JGR_VEHICLE_NEAR,JGR_ARROW_EARLY,JGR_ARROW_CENTER);
#elif JGR_ARROW_CENTER_PROBE
        fprintf(out,"JGR_ARROW_CENTER version=1 build=%s stage=%u mesh_reduced=%u\n",crash_build_id(),schedule.stage,JGR_CITY_MESH_REDUCE);
        fputs("METHOD order=16,27,28,28,27,16 warmup=60 samples=60 simulation=live ME=unchanged publication=chunks64 io_after_measurement=1\n",out);
        fputs("MODES 16=normal_settings 27=billboard_reference 28=exact_center_cache\n",out);
        fprintf(out,"LIMITS native_resolution_all_modes=1 partial_plans_all_modes=1 prop_bounds_all_modes=%u vehicle_near_all_modes=%u early_arrow_bounds_all_modes=%u default_arrow_center=%u exact_view_and_position_bits=1 animation_live=1 centers=queries,hits,computed,view_changes,fallback,evictions prop_us=remainder,placed,traffic,doors_barriers,other_scenery,combat\n",JGR_PROP_BOUNDS,JGR_VEHICLE_NEAR,JGR_ARROW_EARLY,JGR_ARROW_CENTER);
#elif JGR_ARROW_EARLY_PROBE
        fprintf(out,"JGR_ARROW_EARLY version=1 build=%s stage=%u mesh_reduced=%u\n",crash_build_id(),schedule.stage,JGR_CITY_MESH_REDUCE);
        fputs("METHOD order=16,25,26,26,25,16 warmup=60 samples=60 simulation=live ME=unchanged publication=chunks64 io_after_measurement=1\n",out);
        fputs("MODES 16=normal_settings 25=arrow_reference 26=early_arrow_bounds\n",out);
        fprintf(out,"LIMITS native_resolution_all_modes=1 partial_plans_all_modes=1 prop_bounds_all_modes=%u vehicle_near_all_modes=%u default_arrow_early=%u full_animation_envelope=1 current_view_every_draw=1 arrows=queries,rejected,fallback,plane_tests,avoided_billboard_dots,avoided_pose_matrices prop_us=remainder,placed,traffic,doors_barriers,other_scenery,combat\n",JGR_PROP_BOUNDS,JGR_VEHICLE_NEAR,JGR_ARROW_EARLY);
#elif JGR_VEHICLE_NEAR_PROBE
        fprintf(out,"JGR_VEHICLE_NEAR version=1 build=%s stage=%u mesh_reduced=%u\n",crash_build_id(),schedule.stage,JGR_CITY_MESH_REDUCE);
        fputs("METHOD order=16,23,24,24,23,16 warmup=60 samples=60 simulation=live ME=unchanged publication=chunks64 io_after_measurement=1\n",out);
        fputs("MODES 16=normal_settings 23=contact_reference 24=early_vehicle_range\n",out);
        fprintf(out,"LIMITS native_resolution_all_modes=1 partial_plans_all_modes=1 prop_bounds_all_modes=%u default_near=%u previous_pose_preserved=1 contacts=calls,far_skips,body_queries,limb_queries,candidates,contacts,history_resolves,snapshots,reach_us,body_us,query_us,history_us prop_us=remainder,placed,traffic,doors_barriers,other_scenery,combat\n",JGR_PROP_BOUNDS,JGR_VEHICLE_NEAR);
#elif JGR_PROP_BOUNDS_PROBE
        fprintf(out,"JGR_PROP_BOUNDS version=1 build=%s stage=%u mesh_reduced=%u\n",crash_build_id(),schedule.stage,JGR_CITY_MESH_REDUCE);
        fputs("METHOD order=16,21,22,22,21,16 warmup=60 samples=60 simulation=live ME=unchanged publication=chunks64 io_after_measurement=1\n",out);
        fputs("MODES 16=normal_settings 21=bounds_reference 22=early_prop_bounds\n",out);
        fprintf(out,"LIMITS native_resolution_all_modes=1 partial_plans_all_modes=1 retained_props_all_modes=%u material_classify_all_modes=%u default_bounds=%u animated_props_bypass=1 bounds=queries,rejected,unknown,plane_tests,rejected_source_vertices,rejected_source_triangles prop_us=remainder,placed,traffic,doors_barriers,other_scenery,combat\n",JGR_STATIC_PROPS,JGR_MATERIAL_CLASSIFY,JGR_PROP_BOUNDS);
#elif JGR_MATERIAL_CLASSIFY_PROBE
        fprintf(out,"JGR_MATERIAL_CLIP version=1 build=%s stage=%u mesh_reduced=%u\n",crash_build_id(),schedule.stage,JGR_CITY_MESH_REDUCE);
        fputs("METHOD order=16,19,20,20,19,16 warmup=60 samples=60 simulation=live ME=unchanged publication=chunks64 io_after_measurement=1\n",out);
        fputs("MODES 16=normal_settings 19=clip_reference 20=classified_clip\n",out);
        fprintf(out,"LIMITS native_resolution_all_modes=1 partial_plans_all_modes=1 retained_props_all_modes=%u default_classify=%u current_draw_classifications=1 identical_expanded_packets=1 classify=batches,triangles,vertices,accepted,rejected,clipper_calls prop_us=remainder,placed,traffic,doors_barriers,other_scenery,combat\n",JGR_STATIC_PROPS,JGR_MATERIAL_CLASSIFY);
#elif JGR_STATIC_PROP_PROBE
        fprintf(out,"JGR_STATIC_PROPS version=1 build=%s stage=%u mesh_reduced=%u\n",crash_build_id(),schedule.stage,JGR_CITY_MESH_REDUCE);
        fputs("METHOD order=16,18,17,17,18,16 warmup=60 samples=60 simulation=live ME=unchanged publication=chunks64 io_after_measurement=1\n",out);
        fputs("MODES 16=normal_settings 18=copying_props 17=retained_props\n",out);
        fputs("LIMITS native_resolution_all_modes=1 partial_plans_all_modes=1 chains_all_modes=0 normal_before_after=1 resident=draws,vertices,readback_copy_bytes_saved,submission_copy_bytes_saved,published_bytes,allocation_fallbacks pinned_until_GE_fence=1 animated_props_unchanged=1\n",out);
#else
        fprintf(out,"JGR_CITY_PARTIAL version=2 build=%s stage=%u mesh_reduced=%u\n",crash_build_id(),schedule.stage,JGR_CITY_MESH_REDUCE);
        fputs("METHOD order=16,10,15,15,10,16 warmup=60 samples=60 simulation=live ME=unchanged publication=chunks64 io_after_measurement=1\n",out);
        fputs("MODES 10=native_reference 15=partial_plans 16=normal_settings\n",out);
        fputs("LIMITS native_resolution_all_modes=1 full_geometry_all_modes=1 mesh_plan_strips_all_modes=1 material_order_all_modes=1 palette_trim_all_modes=1 chains_all_modes=0 normal_before_after=1 preserve_final_cache=1 partial=batches,source_triangles,certified_inside,live_triangles,clip_calls,emitted_vertices current_view_checks=1\n",out);
#endif
#else
        fprintf(out,"JGR_CITY_CHAIN version=1 build=%s stage=%u mesh_reduced=%u\n",crash_build_id(),schedule.stage,JGR_CITY_MESH_REDUCE);
        fputs("METHOD order=10,13,13,10,14 warmup=60 samples=60 simulation=live ME=unchanged publication=chunks64_weighted io_after_measurement=1\n",out);
        fputs("MODES 10=native_reference 13=city_chains 14=city_hotspots\n",out);
        fputs("LIMITS native_resolution_all_modes=1 full_geometry_all_modes=1 mesh_plan_strips_all_modes=1 material_order_all_modes=1 palette_trim_all_modes=1 chain=lookups,hits,builds,calls,batches,compiled_words prepared_records_revalidated_every_frame=1 mode_14_is_profile_only=1 hotspot_stride=8 hotspot_prepare_details=1\n",out);
#endif
#elif JGR_WORLD_RES_PROBE
        fprintf(out,"JGR_WORLD_RESOLUTION version=1 build=%s stage=%u mesh_reduced=%u default_quarters=%u\n",crash_build_id(),schedule.stage,JGR_CITY_MESH_REDUCE,JGR_WORLD_RESOLUTION);
        fputs("METHOD order=10,11,12,12,11,10 warmup=60 samples=60 simulation=live ME=unchanged publication=chunks64 io_after_measurement=1\n",out);
        fputs("MODES 10=native_480x272 11=world_360x204 12=world_240x136\n",out);
        fputs("LIMITS full_geometry_all_modes=1 mesh_plan_strips_all_modes=1 material_order_all_modes=1 palette_trim_all_modes=1 native_HUD=1 depth_scratch=1 resolution=world_pixels,copy_bytes,resolves copy_bytes_excludes_read_traffic=1 resolve_cpu_in_other=1\n",out);
#elif JGR_CITY_MATERIAL_PROBE
        fprintf(out,"JGR_CITY_MATERIAL version=1 build=%s stage=%u mesh_reduced=%u\n",crash_build_id(),schedule.stage,JGR_CITY_MESH_REDUCE);
        fputs("METHOD order=8,9,10,10,9,8 warmup=60 samples=60 simulation=live ME=unchanged publication=chunks64 io_after_measurement=1\n",out);
        fputs("MODES 8=material_reference 9=small_palette 10=material_order\n",out);
        fputs("LIMITS full_geometry_all_modes=1 mesh_plan_strips_all_modes=1 coarse_timers_all_modes=1 material=sorted_frames,sorted_entries,runs_before,runs_after,bank_palette_uploads,bank_palette_bytes palette_switch_after_frame_fence=1\n",out);
#else
#if JGR_CITY_MESH_REDUCE
        fprintf(out,"JGR_CITY_MESH version=1 build=%s stage=%u\n",crash_build_id(),schedule.stage);
        fputs("GEOMETRY load_time_reduction=1 original_mesh_control=0 max_edge=480 passes=8 midpoint_position_tolerance=0.0009765625 midpoint_uv_tolerance=0.000001 colour_midpoint=exact\n",out);
#else
        fprintf(out,"JGR_CITY_PLAN version=1 build=%s stage=%u\n",crash_build_id(),schedule.stage);
#endif
        fputs("METHOD order=0,7,8,8,7,0 warmup=60 samples=60 simulation=live ME=unchanged publication=chunks64 io_after_measurement=1\n",out);
#if JGR_CITY_MESH_REDUCE
        fputs("MODES 0=mesh_base 7=mesh_plan 8=mesh_plan_strips\n",out);
#else
        fputs("MODES 0=baseline 7=city_plan 8=plan_strips\n",out);
#endif
        fputs("LIMITS full_visuals_all_modes=1 coarse_timers_all_modes=1 plan=lookups,hits,builds,build_vertices,indices,failures\n",out);
#endif
#else
        fprintf(out,"JGR_WORKLOAD version=1 build=%s stage=%u\n",crash_build_id(),schedule.stage);
        fputs("METHOD order=0,1,2,3,4,5,6,6,5,4,3,2,1,0 warmup=20 samples=60 simulation=live ME=unchanged publication=chunks64 io_after_measurement=1\n",out);
        fputs("MODES 0=baseline 1=player_strips 2=city_direct 3=no_player 4=no_city 5=strips_direct 6=timers\n",out);
        fputs("LIMITS modes_2_3_4_5_are_incomplete_visual_upper_bounds=1 city_prepare_retained=1 gameplay_unchanged=1 coarse_timers_all_modes=1 detailed_city_timers_only_mode_6=1 mesh=draws,source_indices,GE_indices,builds\n",out);
#endif
#else
        fprintf(out,"JGR_GE_SCHEDULE version=1 build=%s stage=%u\n",crash_build_id(),schedule.stage);
        fputs("METHOD order=streamed,whole,chunks,chunks,whole,streamed warmup=20 samples=60 simulation=live ME=unchanged no_gpu_wait_added=1 no_hardware_counters=1 default=chunks\n",out);
        fputs("LIMITS scene_drift_checked=1 actor_and_traffic_state_live=1 prior_list_overlaps_next_logic=1 gpu_polls_observe_not_time=1 regular_fps_excludes_probe=1 io_after_measurement=1\n",out);
#endif
        for(unsigned i=0;i<SCHEDULE_BLOCKS;i++) {
            const ScheduleBlock *b=schedule.block+i;const FpsProfileScene *s=&b->scene;
            fprintf(out,"BLOCK index=%u mode=%u frames=%u first=%u last=%u elapsed_us=%llu ge_us=%llu vblank_us=%llu worst_us=%u ticks=%u pedestrians=%u fallbacks=%u publications=%u gpu_start_busy=%u gpu_end_busy=%u gpu_start_stalled=%u gpu_end_stalled=%u gpu_missing=%u observer_us=%llu observer_max_us=%u eye_drift=%.6f forward_drift=%.6f eye=%.6f,%.6f,%.6f forward=%.6f,%.6f clip_bits=",
                i,order[i],b->frames,b->first_frame,b->last_frame,(unsigned long long)b->elapsed_us,
                (unsigned long long)b->ge_us,(unsigned long long)b->vblank_us,b->worst_us,b->ticks,b->pedestrians,b->fallbacks,b->publications,
                b->gpu_start_busy,b->gpu_end_busy,b->gpu_start_stalled,b->gpu_end_stalled,b->gpu_missing,
                (unsigned long long)b->observer_us,b->observer_max_us,sqrtf(b->eye_drift2),sqrtf(b->forward_drift2),
                s->eye[0],s->eye[1],s->eye[2],s->forward_x,s->forward_z);
            for(unsigned k=0;k<16;k++){unsigned bits;memcpy(&bits,b->clip+k,4);fprintf(out,"%s%08x",k ? ",":"",bits);}
            fputs(" cpu_us=",out);values(out,b->cpu_us,FPS_CPU_PHASES);
            fputs(" player_us=",out);values(out,b->player_us,FPS_PLAYER_PHASES);
            fputs(" render_us=",out);values(out,b->render_us,FPS_RENDER_DETAILS);
            fputs(" city_work=",out);values(out,b->work,FPS_CITY_BASE_WORK);
#if JGR_WORKLOAD_PROBE
            fputs(" mesh=",out);values(out,b->mesh,4);
#if (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
            fputs(" prep=",out);values(out,b->prep,6);
#if JGR_CITY_REPLAY_PROBE
            fputs(" replay=",out);values(out,b->replay,8);
#endif
#endif
#if JGR_PROP_WORK_PROBE
            fputs(" prop_work=",out);values(out,b->prop_work,12);
#endif
#if JGR_ARROW_CENTER_PROBE || JGR_ARROW_COMPARE_PROBE || (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
            fputs(" centers=",out);values(out,b->centers,6);
#endif
#if JGR_ARROW_EARLY_PROBE || JGR_ARROW_COMPARE_PROBE || (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
            fputs(" arrows=",out);values(out,b->arrows,6);
#endif
#if JGR_MATERIAL_CLASSIFY_PROBE
            fputs(" classify=",out);values(out,b->classify,6);
#endif
#if JGR_PROP_BOUNDS_PROBE || JGR_ARROW_COMPARE_PROBE || (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
            fputs(" bounds=",out);values(out,b->bounds,6);
#endif
#if JGR_VEHICLE_NEAR_PROBE
            fputs(" contacts=",out);values(out,b->contacts,12);
#endif
#if JGR_PROP_BOUNDS_PROBE || JGR_MATERIAL_CLASSIFY_PROBE || JGR_VEHICLE_NEAR_PROBE || JGR_ARROW_EARLY_PROBE || JGR_ARROW_CENTER_PROBE || JGR_ARROW_COMPARE_PROBE || (JGR_CITY_PREP_PROBE || JGR_CITY_REPLAY_PROBE)
            fputs(" prop_us=",out);values(out,b->props,FPS_PROP_PHASES);
#endif
#if JGR_STATIC_PROP_PROBE
            fputs(" resident=",out);values(out,b->resident,6);
#endif
            fprintf(out," cpu_over_budget=%u over_50ms=%u",b->over_budget,b->over_50ms);
#if JGR_CITY_PLAN_PROBE
            fputs(" plan=",out);values(out,b->plan,6);
#if JGR_CITY_CHAIN_PROBE
#if JGR_CITY_PARTIAL_PROBE
            fputs(" partial=",out);values(out,b->chain,6);
#else
            fputs(" chain=",out);values(out,b->chain,6);
#endif
#endif
#if JGR_WORLD_RES_PROBE
            fputs(" resolution=",out);values(out,b->resolution,3);
#endif
#if JGR_CITY_MATERIAL_PROBE || JGR_WORLD_RES_PROBE || JGR_CITY_CHAIN_PROBE
            fputs(" material=",out);values(out,b->material,6);
#endif
#endif
#endif
            fputc('\n',out);
        }
#if JGR_CITY_CHAIN_PROBE
        fprintf(out,"HOTSPOTS frames=%u visits=%u dropped=%u stride=8 wall_time_includes_memory_contention=1\n",hotspot_frames,hotspot_seen,hotspot_lost);
        if(hotspots)for(unsigned k=0;k<512;k++)if(hotspots[k].key) {
            const CityHotspot *h=hotspots+k;unsigned key=h->key-1;
            fprintf(out,"BATCH index=%u pass=%u instance=%u mask=%u visits=%u samples=%u us=%u max_us=%u source_triangles=%u publications=%u\n",
                key&65535u,(key>>16)&1u,(key>>17)&1u,h->mask,h->visits,h->samples,h->us,h->max_us,h->triangles,h->publications);
        }
#endif
        fprintf(out,"END complete=%u error=%u blocks=%u\n",!schedule.error && schedule.at==SCHEDULE_BLOCKS,schedule.error,schedule.at);
        if(fflush(out) || ferror(out))ok=0;
        if(fclose(out))ok=0;
    }
#if JGR_CITY_CHAIN_PROBE
    stage_chain_probe_release();hotspots=NULL;
#endif
    if(sceIoSync("ms0:",0)<0)ok=0;
    schedule.saved=ok ? 1:2;schedule.slot=slot;schedule.ready=0;return ok;
}
void ge_schedule_status(char *out,unsigned bytes)
{
#if JGR_WORKLOAD_PROBE
#if JGR_CITY_PLAN_PROBE
#if JGR_CITY_CHAIN_PROBE
    if(schedule.running)snprintf(out,bytes,"CITY %u/%u %s - HOLD STILL",schedule.at+1,SCHEDULE_BLOCKS,(order[schedule.at]==WORKLOAD_MATERIAL_ORDER || order[schedule.at]==WORKLOAD_PROP_REFERENCE) ? "REF":workload_names[order[schedule.at]]);
    else if(schedule.requested)snprintf(out,bytes,"CITY TEST WAITING FOR GAMEPLAY");
    else if(schedule.saved)snprintf(out,bytes,"CITY %03u %s",schedule.slot,schedule.saved==2 ? "WRITE FAILED":
        schedule.error==2 ? "MOVED - RETRY":schedule.error ? "CANCELLED - RETRY":"SAVED");
    else snprintf(out,bytes,"TRIANGLE: CITY TEST (~35 SEC)");
#elif JGR_WORLD_RES_PROBE
    if(schedule.running)snprintf(out,bytes,"RES %u/6 %s - HOLD STILL",schedule.at+1,
        order[schedule.at]==WORKLOAD_MATERIAL_ORDER ? "native":workload_names[order[schedule.at]]);
    else if(schedule.requested)snprintf(out,bytes,"RESOLUTION TEST WAITING FOR GAMEPLAY");
    else if(schedule.saved)snprintf(out,bytes,"RES %03u %s",schedule.slot,schedule.saved==2 ? "WRITE FAILED":
        schedule.error==2 ? "MOVED - RETRY":schedule.error ? "CANCELLED - RETRY":"SAVED");
    else snprintf(out,bytes,"TRIANGLE: RESOLUTION TEST (~35 SEC)");
#elif JGR_CITY_MATERIAL_PROBE
    if(schedule.running)snprintf(out,bytes,"MAT %u/6 - HOLD STILL",schedule.at+1);
    else if(schedule.requested)snprintf(out,bytes,"MATERIAL TEST WAITING FOR GAMEPLAY");
    else if(schedule.saved)snprintf(out,bytes,"MAT %03u %s",schedule.slot,schedule.saved==2 ? "WRITE FAILED":
        schedule.error==2 ? "MOVED - RETRY":schedule.error ? "CANCELLED - RETRY":"SAVED");
    else snprintf(out,bytes,"TRIANGLE: MATERIAL TEST (~35 SEC)");
#elif JGR_CITY_MESH_REDUCE
    if(schedule.running)snprintf(out,bytes,"MESH %u/6 - HOLD STILL",schedule.at+1);
    else if(schedule.requested)snprintf(out,bytes,"MESH TEST WAITING FOR GAMEPLAY");
    else if(schedule.saved)snprintf(out,bytes,"MESH %03u %s",schedule.slot,schedule.saved==2 ? "WRITE FAILED":
        schedule.error==2 ? "MOVED - RETRY":schedule.error ? "CANCELLED - RETRY":"SAVED");
    else snprintf(out,bytes,"TRIANGLE: CITY MESH TEST (~30 SEC)");
#else
    if(schedule.running)snprintf(out,bytes,"CITY %u/6 %s - HOLD STILL",schedule.at+1,workload_names[order[schedule.at]]);
    else if(schedule.requested)snprintf(out,bytes,"CITY TEST WAITING FOR GAMEPLAY");
    else if(schedule.saved)snprintf(out,bytes,"CITY %03u %s",schedule.slot,schedule.saved==2 ? "WRITE FAILED":
        schedule.error==2 ? "MOVED - RETRY":schedule.error ? "CANCELLED - RETRY":"SAVED");
    else snprintf(out,bytes,"TRIANGLE: CITY PLAN TEST (~30 SEC)");
#endif
#else
    if(schedule.running)snprintf(out,bytes,"WORK %u/14 %s - HOLD STILL",schedule.at+1,workload_names[order[schedule.at]]);
    else if(schedule.requested)snprintf(out,bytes,"WORKLOAD WAITING FOR GAMEPLAY");
    else if(schedule.saved)snprintf(out,bytes,"WORK %03u %s",schedule.slot,schedule.saved==2 ? "WRITE FAILED":
        schedule.error==2 ? "MOVED - RETRY":schedule.error ? "CANCELLED - RETRY":"SAVED");
    else snprintf(out,bytes,"TRIANGLE: WORKLOAD TEST (~1 MIN)");
#endif
#else
    if(schedule.running)snprintf(out,bytes,"SCHEDULE %u/6 - HOLD STILL",schedule.at+1);
    else if(schedule.requested)snprintf(out,bytes,"SCHEDULE WAITING FOR GAMEPLAY");
    else if(schedule.saved)snprintf(out,bytes,"SCHEDULE %03u %s",schedule.slot,schedule.saved==2 ? "WRITE FAILED":
        schedule.error==2 ? "MOVED - RETRY":schedule.error ? "CANCELLED - RETRY":"SAVED");
    else snprintf(out,bytes,"TRIANGLE: SCHEDULE COMPARISON");
#endif
}
#endif
