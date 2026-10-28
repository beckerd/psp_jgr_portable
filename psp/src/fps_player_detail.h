#ifndef JGR_FPS_PLAYER_DETAIL_H
#define JGR_FPS_PLAYER_DETAIL_H
#include "fps_profile.h"
/* Function/block boundaries only: no per-bone/triangle timers. Include after
   the platform clock declaration. Installer replay, rival updates and menus
   must not read a clock or contaminate the main player's measurement. */
#if JGR_FPS_LOGGING && !JGR_DEVICE_SETUP
static inline FpsPlayerScope fps_player_detail_begin(unsigned detail)
{
    return fps_profile_player_detail_active(detail) ?
        fps_profile_player_detail_enter(detail,sceKernelGetSystemTimeLow()):(FpsPlayerScope){0};
}
static inline void fps_player_detail_end(FpsPlayerScope *scope)
{
    if(scope->epoch && fps_profile_player_active())
        fps_profile_player_detail_leave(scope,sceKernelGetSystemTimeLow());
}
#define FPS_PLAYER_DETAIL(name,detail) FpsPlayerScope name __attribute__((cleanup(fps_player_detail_end)))=fps_player_detail_begin(detail)
#else
#define FPS_PLAYER_DETAIL(name,detail) ((void)0)
#endif
#endif
