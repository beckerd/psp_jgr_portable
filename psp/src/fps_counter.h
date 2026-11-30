#ifndef JGR_FPS_COUNTER_H
#define JGR_FPS_COUNTER_H
#include <stdint.h>

/* Presented frames per elapsed second, independent of simulation ticks and
   the 60-frame logging window. Unsigned subtraction survives timer wrap. */
typedef struct {
    uint32_t start, frames, tenths;
    int started, ready;
} FpsCounter;

/* Called after entering VBlank. Never burst to catch up after a slow frame. */
static inline int frame_pacer_due(uint32_t last,uint32_t now,int started)
{ return !started || (uint32_t)(now-last)>=2u; }

/* Compare positions of consecutive *presented* gameplay frames. The PSP
   pacer already has the VBlank count, including intervals that miss 30 Hz. */
typedef enum { FPS_MOTION_NONE, FPS_MOTION_GUM_THIRD, FPS_MOTION_SHIBUYA_FIRST, FPS_MOTION_COUNT } FpsMotionMission;
typedef struct { float x,y,z; FpsMotionMission mission; } FpsPlayerPosition;
typedef struct {
    unsigned samples;
    uint64_t before_fence_us,fence_wait_us,shadow_cpu_us,world_triangles,receiver_triangles,retained_city_vertices;
} FpsShadowPacing;
typedef struct {
    unsigned frames,vblanks,two,three,four_or_more,samples;
    uint64_t before_fence_us,fence_wait_us,submit_us;
    FpsShadowPacing shadow[2]; /* Two refreshes, or missed the 30 Hz deadline. */
} FpsMotionPacing;
typedef FpsMotionPacing FpsMissionPacing[FPS_MOTION_COUNT][2];
static inline FpsMotionPacing *fps_motion_interval(FpsMissionPacing counts,FpsPlayerPosition last,
                                                   FpsPlayerPosition next,unsigned blanks)
{
    if(!next.mission || next.mission!=last.mission || !blanks)return 0;
    /* At rest on Shibuya's opening slope, ground contact alternates between
       neighboring float heights. Horizontal travel is still exact. */
    float dy=next.y-last.y;
    int moving=last.x!=next.x || last.z!=next.z || dy>1.f/4096.f || dy< -1.f/4096.f;
    FpsMotionPacing *p=&counts[next.mission][moving];
    p->frames++;p->vblanks+=blanks;
    p->two+=blanks==2;p->three+=blanks==3;p->four_or_more+=blanks>=4;
    return p;
}
#include "diagnostics.h"
#if JGR_RUNTIME_REPORTS
void fps_observe_player(FpsMotionMission mission,float x,float y,float z);
void fps_take_motion_pacing(FpsMissionPacing counts);
int fps_sampling_shibuya(void);
void fps_record_shadow_submission(unsigned cpu_us,unsigned world,unsigned receivers,unsigned retained_vertices);

#else
#define fps_observe_player(...) ((void)0)
#define fps_record_shadow_submission(...) ((void)0)
#define fps_sampling_shibuya() 0
#endif

static inline int fps_counter_present(FpsCounter *s, uint32_t now)
{
    if (!s->started) { s->started=1; s->start=now; return 0; }
    s->frames++;
    uint32_t elapsed=now-s->start;
    if (elapsed<500000u) return 0;
    s->tenths=(uint32_t)(((uint64_t)s->frames*10000000u+elapsed/2)/elapsed);
    s->start=now; s->frames=0; s->ready=1;
    return 1;
}
#endif
