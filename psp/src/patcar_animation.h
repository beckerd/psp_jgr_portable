#ifndef JGR_PATCAR_ANIMATION_H
#define JGR_PATCAR_ANIMATION_H
#include "gang.h"
#include "charanim.h"

static inline int gang_is_patcar(const Gang *g)
{return g->mode==3 && g->kind==11;}

static inline int patcar_motion(int state,const signed char binding[16])
{
    /* State table 1b8c28 -> semantic table 1b620c. */
    /* Movement states 2 through 15 occupy consecutive semantic slots.
       Startup, parked and out-of-range states use the idle slot. */
    return binding[state>=2 && state<=15 ? state-2:11];
}

/* 081610: actions select a RANGE of the turn clip, not a looping motion.
   The action is latched on entering 082864/0829b8; later waypoints must
   not change an already-running turn's direction or endpoint. */
static inline float patcar_turn_end(int action)
{
    switch(action) {
    case 1:case 2:return 10.f;
    case 3:case 4:return 13.f;
    case 5:case 6:return 16.f;
    case 7:case 8:case 9:case 10:return 21.f;
    default:return 0.f;
    }
}

/* 0bdf30/0bdfb0 mode 1 holds the last requested sample. The common model
   sampler intentionally wraps, so keep the vehicle's policy at its caller.
   Read full clip lengths from the resident bank, not another asset table. */
static inline float patcar_render_frame(const Gang *g,const GangMember *m,
    const Chars *bank,int model,int motion,float frame)
{
    if(g->unit_state<2 || g->unit_state==13)return frame;
    if(!bank || !bank->h || (unsigned)model>=bank->h->n_chars)return 0.f;
    const JgcChar *ch=bank->chars+model;
    if((unsigned)motion>=ch->nmotions)return 0.f;
    unsigned frames=bank->motions[ch->motion0+motion].nframes;
    float end=frames ? (float)(frames-1):0.f;
    if(g->unit_state==14 || g->unit_state==15) {
        float turn_end=patcar_turn_end(m->patcar.turn_action);
        if(turn_end<end)end=turn_end;
    }
    return frame<0.f ? 0.f:frame>end ? end:frame;
}

/* Existing legacy actors reset on a rendered motion change. PatCar owns
   its state-entry clock in mover_set_unit_state, including offscreen ticks. */
static inline int gang_render_resets_motion(const Gang *g)
{
    return !gang_source_member(g) && !gang_is_patcar(g) &&
        g->mode!=1 && g->mode!=2 && g->mode!=7 && g->mode!=8 &&
        g->mode!=4 && g->mode!=9 && g->mode!=6 && g->mode!=5;
}
#endif
