#ifndef JGR_STAGE_SIGN_OFFSETS_H
#define JGR_STAGE_SIGN_OFFSETS_H
#include "stage.h"
#define STAGE_SIGN_OFFSET .25f
#define STAGE_SHADOW_OFFSET .25f
#define STAGE_DETACHED_OFFSET .5f
/* Once per validated city load; edits existing sign vertices, never draws. */
int stage_apply_sign_offsets(Stage *s);
int stage_apply_shadow_offsets(Stage *s);
int stage_apply_detached_offsets(Stage *s);
int stage_apply_graffiti_backings(Stage *s);
void stage_apply_shelter_uvs(Stage *s);
#endif
