#ifndef JGR_NPC_ME_H
#define JGR_NPC_ME_H
#include "npc.h"
/* Encounters and hit reporting complete immediately. Street inputs stay
   borrowed until finish: drain before changing lists/collision/audio owners,
   freeing the level, or starting another street tick outside the bracket
   below. View may chain after movement. */
void npcs_update_begin(Npcs *,const Collision *,float dt,float px,float py,float pz,float speed);
void npcs_update_finish(void);
/* Bracket the existing fixed-tick loop. Independent street actors run all
   collected ticks on the ME in order; voice/reaction-dependent actors keep
   exact per-tick CPU commits. List/collision mutations flush before editing. */
void npcs_ticks_begin(Npcs *,unsigned steps);
void npcs_ticks_end(void);
void npcs_me_tick_profile(unsigned out[5]);
/* Same-frame overlap only. Queue visibility after outstanding movement
   without a CPU join, letting both overlap display wait/city preparation.
   Finish before consuming near/opacity. A batch the ME has not finished
   stays in flight: readers see the previous tick, and npcs_update_finish
   must collect it before changing/freeing the actor array or collision.
   Ordinary npcs_view stays synchronous. */
void npcs_view_begin(Npcs *,const float view[16],int fov,float aspect);
void npcs_view_finish(void);
void npcs_me_profile(unsigned out[4]); /* compacted requests: logic jobs/people, view jobs/people */
/* Reserve an early native batch without drawing/reordering GU calls. */
void npcs_prepare_street_draw(Npcs *,Chars *people,const float view[16],float focal);
#endif
