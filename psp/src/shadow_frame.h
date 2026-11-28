#ifndef JGR_SHADOW_FRAME_H
#define JGR_SHADOW_FRAME_H
#include "shadow_actor_job.h"
#include "shadow_city_visibility.h"
#include "shadow_frame_packet.h"
#include "shadow_cadence.h"

typedef struct {
    ShadowCityVisibility city;
    unsigned actor_mask;
    int scene;
    struct {unsigned model,event;float position[3];} caster[SHADOW_FRAME_ACTORS];
} ShadowFrameScene;
/* The retained CPU copy can partition its city index ranges in place.
   Each new worker result starts with zero classified ranges. */
#define SHADOW_STATIONARY_RANGES 64u
typedef struct {uint16_t front,back_first,back,valid;} ShadowStationaryPass;
typedef struct {
    float projection[4];
    unsigned count;
    ShadowStationaryPass pass[SHADOW_STATIONARY_RANGES];
} ShadowStationaryWindings;
typedef struct {
    ShadowPacketView city,actors;
    const float *city_view,*actor_view;
    unsigned caster_mask,city_sector_mask[4];
    float actor_delta[SHADOW_FRAME_ACTORS][3];
    ShadowStationaryWindings *city_windings;
    uint16_t *city_order;
    unsigned ge_pinned;
} ShadowFrameDisplay;
typedef struct {
    LevelShadow assets;
    float view[16],projection[16],planes[6][4];
    ShadowCityVisibility visibility;
    unsigned update_city,update_actors,actors,slot[SHADOW_FRAME_ACTORS];
    unsigned partition_city,partition_actor;
    unsigned max_ranges,max_vertices,max_indices;
    ShadowActorInput actor[SHADOW_FRAME_ACTORS];
} ShadowFrameInput;
typedef struct {unsigned submitted,ready,late,busy,unavailable,overflow,no_memory,empty;
    unsigned held,blank,expired,cancelled,max_age,storage_limited,ready_by_refresh,max_ready_age;
    unsigned city_submitted,city_ready,city_held,city_blank,city_filtered,city_all_filtered,city_ready_by_refresh;
    unsigned partition_requested,partition_admitted,partition_ready;
    unsigned actor_submitted,actor_ready,actor_blank,actor_ready_by_refresh;
    unsigned actor_draw_age0,actor_draw_age1,actor_draw_age2plus,actor_draw_max_age;} ShadowFrameStats;
void shadow_frame_publish_assets(const LevelShadow *);
void shadow_frame_reserve(LevelShadow *);
/* A wanted capture has no worker or workspace. A pending or late ticket
   continues through the ordinary asynchronous result path. */
const ShadowFrameScene *shadow_frame_cpu_required(void);
ShadowFrameInput *shadow_frame_acquire(LevelShadow *,const float view[16],const float projection[16],
                                       const float planes[6][4],const ShadowFrameScene *scene);
void shadow_frame_submit(ShadowFrameInput *);
int shadow_frame_result(ShadowFrameDisplay *);
/* Call after the previous graphics frame has been fenced. The arrays in
   this result remain valid for GE reads until its frame is presented. */
void shadow_frame_pin_display(ShadowFrameDisplay *);
/* After collecting a result, select current-view work to bridge gaps in
   its coverage. The remaining packets in display can still be replayed. */
int shadow_frame_repair(ShadowFrameScene *,ShadowFrameDisplay *,int repair_cast_changes);
void shadow_frame_trim(LevelShadow *);
void shadow_frame_release(LevelShadow *);
void shadow_frame_tick(void);
void shadow_frame_stats(ShadowFrameStats *);
#endif
