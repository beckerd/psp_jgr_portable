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

/* Benz: state table 1c9a50 -> semantic table 1b6408, laid out as the
   PatCar's. */
static inline int benz_motion(int state,const signed char binding[15])
{return binding[state>=2 && state<=15 ? state-2:11];}
/* Bike: state table 1b8f30 -> clip slots of 1b62bc. States 2 through 9 take
   the first eight, the ride loop serves 0, 1 and 10, slot 9 is the rider's
   overlay, 11 through 16 follow. */
static inline int bike_motion(int state)
{
    static const signed char slot[17]={8,8,0,1,2,3,4,5,6,7,8,10,11,12,13,14,15};
    return state>=0 && state<17 ? slot[state]:8;
}

/* 081610 (PatCar, Benz) and 084824 (Bike): actions select a RANGE of the
   turn clip, not a looping motion. The action is latched on entering the
   turn state; later waypoints must not change an already-running turn's
   direction or endpoint. */
static inline float patcar_turn_end(int kind,int action)
{
    static const unsigned char end[2][4]={{10,13,16,21},{7,10,13,19}};
    if(action<1 || action>10)return 0.f;
    return end[kind==12][action>8 ? 3:(action-1)>>1];
}
/* A route vehicle (type 11 PatCar, 12 Bike, 14 Benz) owns its clip clocks
   in its unit task, including offscreen ticks. */
static inline int gang_is_route_vehicle(const Gang *g)
{return g->mode==3;}

/* 0bdf30/0bdfb0 mode 1 holds the last requested sample. The common model
   sampler intentionally wraps, so keep the vehicle's policy at its caller.
   Read full clip lengths from the resident bank, not another asset table.
   Looping states: the cars' idle 13, the Bike's ride 10 and wheel-up 15.
   Turn states: the cars' 14 and 15, the Bike's 11 and 12. */
static inline float patcar_render_frame(const Gang *g,const GangMember *m,
    const Chars *bank,int model,int motion,float frame)
{
    int bike=g->kind==12,state=g->unit_state;
    if(state<2 || state==(bike ? 10:13) || (bike && state==15))return frame;
    if(!bank || !bank->h || (unsigned)model>=bank->h->n_chars)return 0.f;
    const JgcChar *ch=bank->chars+model;
    if((unsigned)motion>=ch->nmotions)return 0.f;
    unsigned frames=bank->motions[ch->motion0+motion].nframes;
    float end=frames ? (float)(frames-1):0.f;
    if(bike ? state==11 || state==12:state==14 || state==15) {
        float turn_end=patcar_turn_end(g->kind,m->patcar.turn_action);
        if(turn_end<end)end=turn_end;
    }
    return frame<0.f ? 0.f:frame>end ? end:frame;
}

/* Existing legacy actors reset on a rendered motion change. */
static inline int gang_render_resets_motion(const Gang *g)
{
    return !gang_source_member(g) && !gang_is_route_vehicle(g) &&
        g->mode!=1 && g->mode!=2 && g->mode!=7 && g->mode!=8 &&
        g->mode!=4 && g->mode!=9 && g->mode!=6 && g->mode!=5;
}
#endif
