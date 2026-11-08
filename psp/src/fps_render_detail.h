#ifndef JGR_FPS_RENDER_DETAIL_H
#define JGR_FPS_RENDER_DETAIL_H
#include "fps_profile.h"
/* Coarse main-thread boundaries only. No clocks for a different parent,
   installer code, or logging-off builds. Never instrument per triangle. */
#if JGR_FPS_LOGGING && !JGR_DEVICE_SETUP
#ifdef __PSP__
#include <pspkernel.h>
#endif
static inline FpsPlayerScope fps_render_detail_begin(unsigned detail)
{
    return fps_profile_render_detail_active(detail) ?
        fps_profile_render_detail_enter(detail,sceKernelGetSystemTimeLow()):(FpsPlayerScope){0};
}
static inline void fps_render_detail_end(FpsPlayerScope *scope)
{
    if(scope->epoch)fps_profile_render_detail_leave(scope,sceKernelGetSystemTimeLow());
}
#define FPS_RENDER_DETAIL(name,detail) FpsPlayerScope name __attribute__((cleanup(fps_render_detail_end)))=fps_render_detail_begin(detail)
#else
#define FPS_RENDER_DETAIL(name,detail) ((void)0)
#endif
#endif
