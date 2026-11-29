#ifndef JGR_GRIND_FRAME_COST_H
#define JGR_GRIND_FRAME_COST_H
#include "diagnostics.h"
#if JGR_GRIND_FRAME_COST
#define GRIND_FRAME_COST_BYTES 24576u
#define FRAME_COST_HUD_LINES 4u
enum {FRAME_COST_SHADOW_OFFER,FRAME_COST_SHADOW_WORLD,FRAME_COST_SHADOW_RECEIVERS,FRAME_COST_SHADOWS};
void frame_cost_pacing(unsigned refreshes,unsigned retire_us,unsigned display_us);
void frame_cost_shadow_end(unsigned phase,unsigned start);
#define FRAME_COST_START(name) unsigned name=sceKernelGetSystemTimeLow()
#define FRAME_COST_END(phase,name) frame_cost_shadow_end(phase,name)
int frame_cost_audio_clock(unsigned *us);
void frame_cost_button(void);
int frame_cost_pending(void);
void frame_cost_save(void);
const char *frame_cost_hud(unsigned row);
#else
#define GRIND_FRAME_COST_BYTES 0u
#define FRAME_COST_START(name) ((void)0)
#define FRAME_COST_END(phase,name) ((void)0)
#define frame_cost_break() ((void)0)
#endif
#endif
