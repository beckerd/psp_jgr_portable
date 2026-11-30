#ifndef JGR_GE_SCHEDULE_PROBE_H
#define JGR_GE_SCHEDULE_PROBE_H
#include "diagnostics.h"
/* Largest supported workload and plain capture, rounded to a cache line.
   ge_schedule_probe.c checks the actual state against this reservation. */
#define GE_SCHEDULE_PROBE_BYTES (JGR_GE_SCHEDULE_PROBE ? (JGR_WORKLOAD_PROBE ? 12992u:4544u):0u)
#if JGR_WORKLOAD_PROBE
enum {WORKLOAD_BASELINE,WORKLOAD_PLAYER_STRIPS,WORKLOAD_CITY_DIRECT,WORKLOAD_NO_PLAYER,
      WORKLOAD_NO_CITY,WORKLOAD_STRIPS_DIRECT,WORKLOAD_TIMERS,WORKLOAD_CITY_PLAN,WORKLOAD_PLAN_STRIPS,WORKLOAD_SMALL_PALETTE,WORKLOAD_MATERIAL_ORDER,
      WORKLOAD_WORLD_75,WORKLOAD_WORLD_50,WORKLOAD_CITY_CHAIN,WORKLOAD_CITY_HOTSPOTS,WORKLOAD_CITY_PARTIAL,WORKLOAD_NORMAL,WORKLOAD_STATIC_PROPS,WORKLOAD_PROP_REFERENCE,WORKLOAD_CLIP_REFERENCE,WORKLOAD_MATERIAL_CLASSIFY,WORKLOAD_BOUNDS_REFERENCE,WORKLOAD_PROP_BOUNDS,WORKLOAD_CONTACT_REFERENCE,WORKLOAD_VEHICLE_NEAR,WORKLOAD_ARROW_REFERENCE,WORKLOAD_ARROW_EARLY,WORKLOAD_CENTER_REFERENCE,WORKLOAD_ARROW_CENTER,WORKLOAD_ARROW_BOTH,WORKLOAD_PREP_REFERENCE,WORKLOAD_CITY_PREP_REUSE,
    WORKLOAD_REPLAY_REFERENCE,WORKLOAD_CITY_REPLAY,WORKLOAD_MODES};
unsigned ge_schedule_workload(void);
void ge_schedule_city_scope(int active);
int ge_schedule_city_direct(void);
#else
#define ge_schedule_city_scope(active) ((void)0)
#define ge_schedule_city_direct() 0
#endif
#if JGR_CITY_CHAIN_PROBE
extern unsigned ge_schedule_hotspot_active;
typedef struct {unsigned slot,stamp,writes;} GeCityBatchSample;
GeCityBatchSample ge_schedule_batch_begin(unsigned key,unsigned mask,unsigned triangles);
void ge_schedule_batch_end(const GeCityBatchSample *sample);
static inline void ge_schedule_batch_close(GeCityBatchSample *sample)
{if(sample->slot)ge_schedule_batch_end(sample);}
#endif
#if JGR_GE_SCHEDULE_PROBE
#include "fps_profile.h"
void ge_schedule_request(void);
int ge_schedule_running(void);
void ge_schedule_cancel(void);
void ge_schedule_logic_begin(void);
void ge_schedule_player_gpu(unsigned ending,int status);
void ge_schedule_scene(unsigned frame,unsigned stage,int eligible,const float clip[16]);
void ge_schedule_submit(void);
void ge_schedule_sample(const FpsProfileTotal *,const FpsProfileScene *,unsigned observer_started);
int ge_schedule_ready(void);
int ge_schedule_save(void);
void ge_schedule_status(char *out,unsigned bytes);
#endif
#endif
