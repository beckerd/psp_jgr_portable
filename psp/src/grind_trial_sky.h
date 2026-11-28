#ifndef JGR_GRIND_TRIAL_SKY_H
#define JGR_GRIND_TRIAL_SKY_H
#include "stage.h"

/* Call after stage_prepare_draw. A fresh city draw can insert the sky
   between its opaque and translucent passes without splitting a replay. */
int stage_can_draw_late_sky(const Stage *s);
void stage_draw_with_sky(Stage *s,const float planes[6][4],const float clip[16],int cullmode,
                         void (*draw_sky)(void *),void *sky_view);
unsigned stage_late_sky_frames(void);
#endif
