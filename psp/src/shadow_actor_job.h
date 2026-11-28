#ifndef JGR_SHADOW_ACTOR_JOB_H
#define JGR_SHADOW_ACTOR_JOB_H
#include "level_shadow.h"

typedef struct {
    float pos[2][3],scl[2][3];
    int16_t ang[2][3];
    unsigned keyed;
} ShadowOverlayKeys;
/* Owned frame input. The producer publishes only the used pose and overlay
   prefixes. Two raw keys per animated channel preserve source rounding. */
typedef struct {
    unsigned model,bones,overlay_bones;
    float overlay_t,overlay_weight;
    float root[16];
    CharPose pose[64];
    ShadowOverlayKeys overlay[64];
} ShadowActorInput;

/* One scratch per worker, reused across the skaters in submission order. */
typedef struct {
    unsigned phase,bone,piece,exits;
    float root[16],light[3],exit_plane[4][3],exit_scale[4],cap_far_limit;
    float matrices[64][16],bone_lights[64][3];
} ShadowActorJob;

/* Main thread: capture an available gameplay pose and any active overlay.
   No pose-cache joins and no retained animation-bank pointers. */
int shadow_actor_snapshot(ShadowActorInput *out,const LevelShadow *shadows,const Chars *base,
    unsigned model,const CharPose *prepared,const float root[16],const Chars *overlay_bank,
    unsigned overlay_model,int overlay_motion,float overlay_frame,float overlay_blend);

/* Worker: start with phase=0. Returns 0 for more work, 1 when complete,
   or -1 on invalid input/volume. The callback consumes a piece immediately. */
int shadow_actor_job_step(ShadowActorJob *job,const LevelShadow *shadows,const ShadowActorInput *actor,
    const float view[16],const float projection[16],int current_view,LevelShadowSubmit submit,void *context);
#endif
