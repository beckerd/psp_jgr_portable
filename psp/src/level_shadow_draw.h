#ifndef JGR_LEVEL_SHADOW_DRAW_H
#define JGR_LEVEL_SHADOW_DRAW_H
#include "level_shadow.h"
#include "shadow_cost.h"
#include "shadow_frame.h"
#ifndef JGR_LEVEL_SHADOWS
#define JGR_LEVEL_SHADOWS 1
#endif
#define SHADOW_ACTOR_BATCH_BYTES 14208u
typedef struct {unsigned frames,city_meshes,player_meshes,triangles,clipped_triangles,bytes,draws,prepare_us,submit_us,overflow,timed_frames,actor_skips,retained_triangles,selective_meshes;
    unsigned world_triangles,receiver_triangles,resolve_sprites,stencil_clears,offscreen_triangles;} LevelShadowProfile;
/* Every frame owns its packets in the existing GU arena. Prepare once;
   opaque receivers use city+player, actor receivers use city alone. */
void level_shadow_draw_frame(const float view[16],const float projection[16]);
void level_shadow_draw_resume(void);
void level_shadow_draw_display(const ShadowFrameDisplay *);
void level_shadow_draw_import(const ShadowFramePackets *);
/* Source view is the camera at capture. Actor displacements are in world
   coordinates, one per stable gameplay slot. NULL selects no correction.
   Bit 0 enables city ranges; bits 1..5 enable the individual skaters. */
void level_shadow_draw_replay(const ShadowPacketView *,const float source_view[16],
                              const float actor_delta[SHADOW_FRAME_ACTORS][3],unsigned caster_mask);
void level_shadow_draw_begin(const float view[16],const float projection[16]);
/* Consecutive unclipped pieces may share one indexed packet. Clipped or
   capacity-limited pieces retain the ordinary capture path and ordering. */
void level_shadow_draw_actor_begin(void);
void level_shadow_draw_actor_end(void);
void level_shadow_draw_prepared(void);
void level_shadow_draw_capture(void *player,const float (*)[3],unsigned,const uint16_t *,unsigned);
void level_shadow_draw_world(void);
void level_shadow_draw_receivers_begin(void);
void level_shadow_draw_receiver(int opaque);
void level_shadow_draw_receivers_end(void);
void level_shadow_draw_profile(LevelShadowProfile *);
#endif
