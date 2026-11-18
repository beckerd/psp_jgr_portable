#ifndef JGR_SKY_ME_H
#define JGR_SKY_ME_H
#include "charanim.h"
/* Two GE-owned output buffers and one ME workspace replace list arena RAM.
   Banks must be published by chars_load and remain immutable while owned.
   Fence with sky_me_forget before mutation/reload; publish changed assets
   before the next begin. Dynamic roots and planes are copied each request. */
#define SKY_ME_WORK_BYTES (112u*1024u)
typedef struct {unsigned submitted,drawn,late,busy,unavailable,cancelled,overflow,cpu_draws;} SkyMeProfile;
void sky_me_begin(Chars *,const int models[3],const float roots[3][16],unsigned count,const float planes[6][4]);
/* Never joins: false asks the caller to draw the current camera on the CPU. */
int sky_me_draw(Chars *,const int models[3],const float roots[3][16],unsigned count,const float planes[6][4]);
void sky_me_forget(Chars *); /* fences only during resource teardown */
void sky_me_profile(SkyMeProfile *); /* cumulative, all states */
#endif
