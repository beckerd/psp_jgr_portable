#ifndef JGR_FPS_PLAYER_SCOPE_H
#define JGR_FPS_PLAYER_SCOPE_H
#include "fps_profile.h"
/* Include after the platform clock declaration. These coarse scopes are
   inactive outside LOGIC_PLAYER, including rival/spray/menu callbacks.
   Cleanup restores the parent even on early returns; frame/phase changes
   invalidate saved scopes. No gameplay logging or allocation. */
#if JGR_FPS_LOGGING
static inline FpsPlayerScope fps_player_scope_begin(unsigned phase)
{
    return fps_profile_player_active() ? fps_profile_player_enter(phase,sceKernelGetSystemTimeLow()):(FpsPlayerScope){0};
}
static inline void fps_player_scope_end(FpsPlayerScope *scope)
{
    if(scope->epoch && fps_profile_player_active())fps_profile_player_leave(scope,sceKernelGetSystemTimeLow());
}
#define FPS_PLAYER_SCOPE(name,phase) FpsPlayerScope name __attribute__((cleanup(fps_player_scope_end)))=fps_player_scope_begin(phase)
#else
#define FPS_PLAYER_SCOPE(name,phase) ((void)0)
#endif
#endif
