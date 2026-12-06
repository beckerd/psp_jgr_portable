#ifndef JGR_CHARANIM_SCOPE_H
#define JGR_CHARANIM_SCOPE_H
#include "charanim.h"
/* Render helpers added for the Shibuya frame-rate work (2026-10). Kept out
   of charanim.h so the native replay source identity stays unchanged. */
enum { CHAR_SHADOW_UNBOUNDED=1, CHAR_SHADOW_BOUNDED=2 };
/* Each bounded opaque draw supplies its posed box or an all-motion
   envelope. An unknown box requires the complete city shadow pass. */
void chars_shadow_bounds(void (*hook)(const float box[2][3]));
/* Load only geometry and textures used by the selected JGC rows. */
int chars_load_rows(Chars *,const char *path,unsigned model_mask);
/* Camera-space normal light for PVR intensity-coloured HUD meshes.
   Use PSP view coordinates and close the scope with NULL. */
void chars_hud_normal_lighting(const CharLight *light);
/* Scene-specific lights take precedence over the current stage's PLAY pair. */
typedef struct {
    const CharLight *normal,*cel;
    const void *actor;
    int source,mesh;
} CharSkaterScope;
void chars_skater_stage(const CharLight lights[2]);
CharSkaterScope chars_skater_begin(const void *owner);
void chars_skater_end(CharSkaterScope saved);
/* 1: the members of a rival gang, those who wait at their places and the
   three of a chase, take the skaters' two-tone light, vertex by vertex, as
   the player does. Off since 2026-12-05: they are drawn in their plain
   colours by the GE alone, which leaves no work per frame for the CPU. The
   player, a lone challenger and the skaters among the pedestrians keep the
   light. */
#ifndef JGR_RIVAL_LIGHTING
#define JGR_RIVAL_LIGHTING 0
#endif
/* One GU state setup for a run of draws from one bank (the pedestrian loop). */
void chars_actor_scope_begin(const Chars *bank);
void chars_actor_scope_end(void);
/* Uninterrupted, ordered pickup draws: exact local poses and material state
   are shared; live placement, lighting and geometry remain per pickup. */
void chars_pickups_begin(void);
void chars_pickups_end(void);
void chars_draw_pickup(Chars *,int,const float root[16],float frame,int rest);
/* The node matrices of the most recent posed draw: serial advances once per
   draw that passed culling; the matrix copy fails for bones it did not pose. */
unsigned chars_posed_serial(void);
int chars_posed_matrix(unsigned bone,float out[16]);
/* Complete Media Engine pedestrian rendering: begin before the pedestrian loop, kick
   after it, submit the recorded pedestrians once the other actors are drawn. */
typedef struct {int route,type,flags,knock_motion;float knocked;} CharPedestrianAnimation;
int chars_ped_me_supported(const Chars *);
int chars_draw_street_me(const void *,Chars *,int,float,float,float,float,float,float,
    const CharPedestrianAnimation *,const float *,float);
void chars_ped_me_begin(void);
void chars_ped_me_early_begin(void); /* reserve only; capacity never forces an early GU draw */
void chars_ped_me_continue(void); /* keep the early batch alive during ordinary actor drawing */
void chars_ped_me_kick(void);
void chars_ped_me_submit(void);
void chars_ped_me_mode(int enabled);
void chars_ped_me_profile(unsigned out[5]); /* recorded submitted fallbacks wait_us submit_us */
void chars_ped_occlusion_profile(unsigned out[2]); /* tested hidden; main-thread commit */
/* Current-frame ordinary encounter actors; draw only polls. An unavailable
   result returns zero for the normal CPU renderer, never a stale pose. */
int chars_actor_me_prepare(const void *owner,Chars *,int,const float root[16],int,float);
void chars_actor_me_kick(void);
void chars_actor_me_finish(void); /* cancel unused work without joining */
int chars_actor_me_draw(const void *owner,Chars *,int,const float root[16],int,float);
void chars_actor_me_totals(unsigned out[8]); /* queued drawn culled late unavailable prepare_us submit_us drain_us */
void chars_actor_me_vertex_totals(unsigned out[6]); /* actors vertices gpu_weight_slots_avoided draws command_words vertex_bytes */
#endif
