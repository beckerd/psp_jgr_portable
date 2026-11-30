#ifndef JGR_RIVAL_BODY_H
#define JGR_RIVAL_BODY_H
#include "player.h"

/* An upright capsule in world space. The endpoints are heights above the
   actor root. Locomotion and the rendered skeleton remain independent. */
typedef struct {
    float pos[3],previous[3];
    float radius,low,high;
} RivalBody;

/* Shared skater contact volume, measured from the chase poses.
   The endpoints are lower during a grind and rise during a jump. */
#define SKATER_BODY_RADIUS 3.625f
static inline void skater_body_heights(const Player *p,float *low,float *high)
{
    if(p->grinding || p->state==3){*low=3.f;*high=9.f;}
    else if(p->state==2){*low=6.f;*high=15.f;}
    else {*low=4.f;*high=12.f;}
}

enum RivalBodyKind {RIVAL_BODY_NONE,RIVAL_BODY_TAGGER,RIVAL_BODY_SKATER};
typedef struct {
    enum RivalBodyKind kind;
    float separation[3],previous_offset[2],other_step[3];
    float distance_sq,speed_sq;
} RivalBodyContact;

void rival_body_skater(RivalBody *body,const Player *player,const float previous[3]);
int rival_body_pair(const RivalBody *a,const RivalBody *b,
                    RivalBodyContact *first,RivalBodyContact *second);
int rival_body_tagger(const RivalBody *player,const float position[3],const float previous[3],
                      RivalBodyContact *hits);
int rival_body_resolve_angles(const RivalBodyContact *hits,const int32_t angles[3],
                             int *mode,int *yaw,float *other_speed);
int rival_body_resolve(const RivalBodyContact *hits,const Player *player,
                       int *mode,int *yaw,float *other_speed);
#endif
