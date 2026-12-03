#ifndef JGR_HUD_STATE_H
#define JGR_HUD_STATE_H
#include <stdint.h>
/* 0323d0/032450, task fields +6c,70,74,78,7c,80,81,84. */
typedef struct {
    int phase,maximum,target,previous,displayed,low,healing;
    uint32_t angle;
    int mode; /* +94: 1 for the result's own display (036492) */
} HealthHud;
typedef struct {int entry;float x,y,scale;} HudGlyph;
/* 04ffd8/05001c/0500cc, original timer task 21. Update and presentation
   are separate: hidden presentation must not emit countdown voices. */
typedef struct {
    int phase,mode,ticks,countdown,clock,owned,previous,initial;
    float frame;
} TimerHud;
void timer_hud_init(TimerHud *,int mission_kind,int mode);
void timer_hud_tick(TimerHud *,int live_ticks);
int timer_hud_present(TimerHud *,unsigned flags,int *voice);
void timer_hud_position(const TimerHud *,float *x,float *y);
void health_hud_init(HealthHud *,int maximum);
void health_hud_tick(HealthHud *,int current,int low_threshold,int result_mode);
uint32_t health_hud_color(const HealthHud *,float (*sine)(int));
void health_hud_bar(int value,float out[8]); /* four DC-space strip vertices */
/* 04fcc0/04ff04: right-aligned seconds.hundredths, NOT minutes:seconds. */
int hud_timer_glyphs(int ticks,float x,float y,float scale,HudGlyph out[16]);
/* 04f9ac, source constant-width, right-aligned font. */
int hud_score_glyphs(int value,float x,float y,float scale,HudGlyph out[16]);
enum { HUD_HIDE_HEALTH=2,HUD_HIDE_SCORE=4,HUD_HIDE_TIME=8,HUD_HIDE_CANS=16 };
/* 06d718 (mission clear, phase 1) and 06d640 (failure, phase 2) delete HUD
   parent task 1a; its health display, the score line 035f98 that display
   makes in mode 0, the timer and the can display go with it. Only the
   result task makes displays again (RecruitResult.displays, in HUD_HIDE
   bits), and never a score line; the failure task 032968 makes none.
   Returns the mission's flags with everything hidden that is not there. */
static inline unsigned hud_outcome_flags(unsigned mission_flags,int mission_phase,unsigned result_displays)
{
    const unsigned play=HUD_HIDE_HEALTH|HUD_HIDE_SCORE|HUD_HIDE_TIME|HUD_HIDE_CANS;
    if(mission_phase!=1 && mission_phase!=2)return mission_flags;
    return mission_flags|(play&~(result_displays&~(unsigned)HUD_HIDE_SCORE));
}
#endif
