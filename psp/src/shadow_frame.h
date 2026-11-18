#ifndef JGR_SHADOW_FRAME_H
#define JGR_SHADOW_FRAME_H
#include "shadow_actor_job.h"
#include "shadow_city_visibility.h"
#include "shadow_frame_packet.h"

#define SHADOW_REFRESH_FRAMES 10u
/* A completed pose stays drawable while its scheduled replacement finishes. */
#define SHADOW_MAX_AGE (2u*SHADOW_REFRESH_FRAMES)
typedef struct {
    ShadowCityVisibility city;
    unsigned actor_mask;
    int scene;
    struct {unsigned model,event;float position[3];} caster[SHADOW_FRAME_ACTORS];
} ShadowFrameScene;
typedef struct {
    ShadowPacketView packets;
    const float *source_view;
    unsigned caster_mask;
    float actor_delta[SHADOW_FRAME_ACTORS][3];
} ShadowFrameDisplay;
typedef struct {
    LevelShadow assets;
    float view[16],projection[16],planes[6][4];
    ShadowCityVisibility visibility;
    unsigned actors,slot[SHADOW_FRAME_ACTORS];
    unsigned max_ranges,max_vertices,max_indices;
    ShadowActorInput actor[SHADOW_FRAME_ACTORS];
} ShadowFrameInput;
typedef struct {unsigned submitted,ready,late,busy,unavailable,overflow,no_memory,empty;
    unsigned held,blank,expired,cancelled,max_age,storage_limited;} ShadowFrameStats;
void shadow_frame_publish_assets(const LevelShadow *);
ShadowFrameInput *shadow_frame_acquire(LevelShadow *,const float view[16],const float projection[16],
                                       const float planes[6][4],const ShadowFrameScene *scene);
void shadow_frame_submit(ShadowFrameInput *);
int shadow_frame_result(ShadowFrameDisplay *);
void shadow_frame_trim(LevelShadow *);
void shadow_frame_release(LevelShadow *);
void shadow_frame_tick(void);
void shadow_frame_stats(ShadowFrameStats *);
#endif
