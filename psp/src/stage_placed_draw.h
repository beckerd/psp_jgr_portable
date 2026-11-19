#ifndef JGR_STAGE_PLACED_DRAW_H
#define JGR_STAGE_PLACED_DRAW_H
#include "stage.h"
/* Parked objects clamp both texture axes. Grind light strips repeat their
   scrolling texture horizontally. Pass -1 for an ordinary set object. */
void stage_draw_placed_object(Stage *s,StageObjectBatch *batch,int object,const float clip[16],
                              int scrolling_texture,float scroll_v);
/* The distant Kogane factory has painted windows. Use its open shell while
   the breakable models supply that row, including the shattering animation. */
void stage_kogane_window_openings(Stage *s,int needed);
#endif
