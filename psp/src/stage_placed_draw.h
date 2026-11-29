#ifndef JGR_STAGE_PLACED_DRAW_H
#define JGR_STAGE_PLACED_DRAW_H
#include "stage.h"
struct GrindLightJob;
void stage_grind_lights_scope(const struct GrindLightJob *job);
int stage_grind_lights_depth(const Stage *s);
/* Parked objects clamp both texture axes. Grind light strips repeat their
   scrolling texture horizontally. Pass -1 for an ordinary set object. */
void stage_draw_placed_object(Stage *s,StageObjectBatch *batch,int object,const float clip[16],
                              int scrolling_texture,float scroll_v);
void stage_draw_parked_part(Stage *s,StageObjectBatch *batch,int idx,const float clip[16],int body);
/* The distant Kogane factory has painted windows. Use its open shell while
   the breakable models supply that row, including the shattering animation. */
void stage_kogane_window_openings(Stage *s,int needed);
#endif
