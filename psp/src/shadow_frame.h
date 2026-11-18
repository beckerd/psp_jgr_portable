#ifndef JGR_SHADOW_FRAME_H
#define JGR_SHADOW_FRAME_H
#include "shadow_actor_job.h"
#include "shadow_city_visibility.h"
#include "shadow_frame_packet.h"

#define SHADOW_FRAME_ACTORS 5u /* player plus four rival slots */
typedef struct {
    LevelShadow assets;
    float view[16],projection[16],planes[6][4];
    ShadowCityVisibility visibility;
    unsigned actors;
    ShadowActorInput actor[SHADOW_FRAME_ACTORS];
} ShadowFrameInput;
typedef struct {unsigned submitted,ready,late,busy,unavailable,overflow,no_memory,empty;} ShadowFrameStats;
void shadow_frame_publish_assets(const LevelShadow *);
ShadowFrameInput *shadow_frame_acquire(LevelShadow *,const float view[16],const float projection[16],
                                       const float planes[6][4]);
void shadow_frame_submit(ShadowFrameInput *);
const ShadowFramePackets *shadow_frame_result(void);
void shadow_frame_trim(LevelShadow *);
void shadow_frame_release(LevelShadow *);
void shadow_frame_tick(void);
void shadow_frame_stats(ShadowFrameStats *);
#endif
