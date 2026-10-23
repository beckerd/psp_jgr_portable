#ifndef JGR_FPS_PROFILE_H
#define JGR_FPS_PROFILE_H
#include <stdint.h>
#include "diagnostics.h"
/* Independent, coarse presentation/FPS capture. No detailed actor clocks,
   fixture probes or periodic disk writes are enabled by this option. */
#ifndef JGR_FPS_LOGGING
#define JGR_FPS_LOGGING 0
#endif
#if JGR_DIAGNOSTICS || JGR_FPS_LOGGING
#define JGR_WAIT_CLOCK() sceKernelGetSystemTimeLow()
#else
#define JGR_WAIT_CLOCK() 0u
#endif
#define FPS_PROFILE_WINDOWS 16u
#define FPS_PROFILE_STAGES 7u
#define FPS_PROFILE_BYTES (JGR_FPS_LOGGING ? 2048u:0u)
typedef struct {
    uint64_t elapsed_us,ge_us,vblank_us,ped_wait_us,render_wait_us;
    unsigned frames,worst_us,over_50ms,over_100ms,ped_jobs,ped_fallbacks;
} FpsProfileTotal;
typedef struct {FpsProfileTotal total;unsigned serial,stage;} FpsProfileWindow;
#if JGR_FPS_LOGGING
/* Main thread only. Context is latched with its submitted display list,
   never inferred from the next frame's gameplay/menu state. */
void fps_profile_gameplay(unsigned stage,int active);
void fps_profile_work(unsigned wait_us,unsigned render_wait_us,unsigned jobs,unsigned fallbacks);
void fps_profile_submit(void);
void fps_profile_present(uint32_t now,unsigned ge_us,unsigned vblank_us);
/* Exclude loading, pause/log I/O and suspend intervals, including a pending
   presentation. Retain the partial sample and all cumulative totals. */
void fps_profile_break(void);
void fps_profile_total(unsigned stage,FpsProfileTotal *out); /* 0 = all gameplay */
unsigned fps_profile_window_count(void);
int fps_profile_window(unsigned serial,FpsProfileWindow *out);
#else
static inline void fps_profile_gameplay(unsigned s,int a){(void)s;(void)a;}
static inline void fps_profile_work(unsigned w,unsigned r,unsigned j,unsigned f){(void)w;(void)r;(void)j;(void)f;}
static inline void fps_profile_submit(void){}
static inline void fps_profile_present(uint32_t n,unsigned g,unsigned v){(void)n;(void)g;(void)v;}
static inline void fps_profile_break(void){}
#endif
#endif
