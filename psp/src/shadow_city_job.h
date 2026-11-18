#ifndef JGR_SHADOW_CITY_JOB_H
#define JGR_SHADOW_CITY_JOB_H
#include "level_shadow.h"
#include "shadow_city_visibility.h"

typedef struct {
    unsigned placement,index;
    ShadowCityRange range;
    float plane_length[6],vertices[SHADOW_CITY_MAX_VERTICES][3];
} ShadowCityJob;

/* Zero the job before its first step. Each step handles at most one placement
   and a bounded triangle batch, so foreground ME owners can run between
   chunks. The caller owns all inputs until the last step returns 1. */
int shadow_city_job_step(ShadowCityJob *,const LevelShadow *,const ShadowCityVisibility *,
                         const float view[16],const float planes[6][4],LevelShadowSubmit,void *);
#endif
