#ifndef JGR_LEVEL_SHADOW_DRAW_H
#define JGR_LEVEL_SHADOW_DRAW_H
#include "level_shadow.h"
#include "shadow_cost.h"
#include "shadow_frame.h"
#ifndef JGR_LEVEL_SHADOWS
#define JGR_LEVEL_SHADOWS 1
#endif
/* 1: rivals cast shadow volumes as the player does. Off since 2026-12-01:
   on the PSP three rivals cost 2.75 ms of a 28 ms frame in Noise Reduction,
   a level that missed 30 FPS whenever the player skated. The player's own
   shadow and the building shade on every character do not depend on it. */
#ifndef JGR_RIVAL_SHADOWS
#define JGR_RIVAL_SHADOWS 0
#endif
#define SHADOW_ACTOR_BATCH_BYTES 14208u
typedef struct {unsigned frames,city_meshes,player_meshes,triangles,clipped_triangles,bytes,draws,prepare_us,submit_us,overflow,timed_frames,actor_skips,retained_triangles,selective_meshes;
    unsigned world_triangles,receiver_triangles,resolve_sprites,stencil_clears,offscreen_triangles;} LevelShadowProfile;
/* Packets reference GU arena data or completed geometry pinned for this
   frame. The world receives city and skater shadows. Actors receive city. */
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
float level_shadow_draw_cpu_projection(const float projection[16]);
/* Consecutive unclipped pieces may share one indexed packet. Clipped or
   capacity-limited pieces retain the ordinary capture path and ordering. */
void level_shadow_draw_actor_begin(void);
void level_shadow_draw_actor_end(void);
void level_shadow_draw_prepared(void);
void level_shadow_draw_capture(void *player,const float (*)[3],unsigned,const uint16_t *,unsigned);
typedef void (*LevelShadowWallPass)(void *,const uint32_t active[SHADOW_CITY_MAX_PLACEMENTS/32]);
typedef void (*LevelShadowWallGeometry)(void *);
/* A pass between world-city and skater volumes. The original callback
   replays the opaque receiver's exact depth geometry (including clipping).
   For a mixed face the regions callback replays disjoint sections that
   differ from the base winding twice. Positive winding follows GE INCR. */
void level_shadow_draw_wall_pass(LevelShadowWallPass,void *);
const uint32_t *level_shadow_draw_city_active(void);
void level_shadow_draw_wall(LevelShadowWallGeometry original,LevelShadowWallGeometry regions,
                            void *context,int base_winding,int mixed);
void level_shadow_draw_wall_original_triangles(const float (*vertices)[3],unsigned count);
void level_shadow_draw_wall_region(const float (*vertices)[3],unsigned count,int winding);
/* Use when source clipping produced a triangle list instead of a single fan. */
void level_shadow_draw_wall_region_triangles(const float (*vertices)[3],unsigned count,int winding);
void level_shadow_draw_wall_region_indexed(const float (*vertices)[3],const uint16_t *indices,
                                          unsigned index_count,int winding);
void level_shadow_draw_city_placement(unsigned placement);
enum { SHADOW_DRAWN_CITY=1, SHADOW_DRAWN_SKATER=2 };
unsigned level_shadow_draw_world(void);
int level_shadow_draw_receivers_begin(void);
void level_shadow_draw_receiver_bounds(const float box[2][3]);
/* Opt in before importing city packets for a native 480x272 view. With
   bound_receivers off, the GE masks the full replay at marked pixels. */
void level_shadow_draw_native_view(int bound_receivers);
/* Retain only receiver lighting during a continuous native-resolution gameplay view. */
void level_shadow_draw_receiver_cadence(unsigned frame,int mission,int set,unsigned trial);
int level_shadow_draw_skater_begin(void);
void level_shadow_draw_skater_end(const float box[2][3]);
void level_shadow_draw_receiver(int opaque);
void level_shadow_draw_receivers_end(void);
void level_shadow_submission_counts(unsigned *world,unsigned *receivers);
void level_shadow_draw_profile(LevelShadowProfile *);
#endif
