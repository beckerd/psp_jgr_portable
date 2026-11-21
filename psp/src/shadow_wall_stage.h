#ifndef JGR_SHADOW_WALL_STAGE_H
#define JGR_SHADOW_WALL_STAGE_H

#include "shadow_wall_sections.h"

typedef struct ShadowWallStage ShadowWallStage;
ShadowWallStage *shadow_wall_stage_load(const Stage *,const LevelShadow *);
void shadow_wall_stage_free(ShadowWallStage *);
void shadow_wall_stage_offer(ShadowWallStage *,const float eye[3]);

#endif
