#ifndef JGR_SHADOW_CITY_JOB_H
#define JGR_SHADOW_CITY_JOB_H
#include "level_shadow.h"
#include "shadow_city_visibility.h"

typedef struct {
    float vertices[SHADOW_CITY_ROTATIONS][SHADOW_CITY_ROTATED_VERTICES][3];
    float min_z[SHADOW_CITY_ROTATIONS],max_z[SHADOW_CITY_ROTATIONS];
    unsigned valid;
} ShadowCityRotations;
typedef struct {
    unsigned placement,index;
    ShadowCityRange range;
    float plane_length[6],vertices[SHADOW_CITY_MAX_VERTICES][3];
    ShadowCityRotations *rotations;
    const ShadowCityMesh *mesh;
    float far_depth;
} ShadowCityJob;

/* Zero the job before its first step. Each step emits at most one placement's
   bounded triangle batch or skips up to eight unqualified placements.
   The caller owns all inputs until the last step returns 1. */
int shadow_city_job_step(ShadowCityJob *,const LevelShadow *,const ShadowCityVisibility *,
                         const float view[16],const float planes[6][4],LevelShadowSubmit,void *);
#endif
