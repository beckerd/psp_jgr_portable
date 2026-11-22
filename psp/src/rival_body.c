#include "rival_body.h"
#include <math.h>
#include <string.h>

void rival_body_skater(RivalBody *body,const Player *p,const float previous[3])
{
    body->pos[0]=p->x;body->pos[1]=p->y;body->pos[2]=p->z;
    memcpy(body->previous,previous ? previous:body->pos,sizeof body->previous);
    /* Measured chase poses crouch on rails and lift their skates in air.
       One volume represents the central body through each stance. */
    body->radius=3.625f;
    if(p->grinding || p->state==3) {body->low=3.f;body->high=9.f;}
    else if(p->state==2) {body->low=6.f;body->high=15.f;}
    else {body->low=4.f;body->high=12.f;}
}

static int bodies_overlap(const RivalBody *a,const RivalBody *b)
{
    float dx=a->pos[0]-b->pos[0],dz=a->pos[2]-b->pos[2];
    float radius=a->radius+b->radius;
    float horizontal=dx*dx+dz*dz,limit=radius*radius;
    if(horizontal>=limit)return 0;
    float dy=a->pos[1]-b->pos[1];
    float gap=fmaxf(0.f,fmaxf(dy+a->low-b->high,b->low-a->high-dy));
    return horizontal+gap*gap<limit;
}

/* Use the nearest opponent to choose recoil direction. The strongest root
   movement still contributes speed when several skaters arrive together. */
static void add_contact(RivalBodyContact *hit,const RivalBody *body,const RivalBody *other,
                        enum RivalBodyKind kind)
{
    if(!hit || hit->kind>kind)return;
    float separation[3],step[3],distance_sq=0.f,speed_sq=0.f;
    for(int k=0;k<3;k++) {
        separation[k]=body->pos[k]-other->pos[k];
        step[k]=other->pos[k]-other->previous[k];
        distance_sq+=separation[k]*separation[k];speed_sq+=step[k]*step[k];
    }
    if(hit->kind!=kind)hit->speed_sq=speed_sq;
    else {
        if(speed_sq>hit->speed_sq)hit->speed_sq=speed_sq;
        if(distance_sq>=hit->distance_sq)return;
    }
    hit->kind=kind;hit->distance_sq=distance_sq;
    memcpy(hit->separation,separation,sizeof separation);memcpy(hit->other_step,step,sizeof step);
    hit->previous_offset[0]=body->previous[0]-other->previous[0];
    hit->previous_offset[1]=body->previous[2]-other->previous[2];
}

int rival_body_pair(const RivalBody *a,const RivalBody *b,RivalBodyContact *first,RivalBodyContact *second)
{
    if(!bodies_overlap(a,b))return 0;
    add_contact(first,a,b,RIVAL_BODY_SKATER);
    add_contact(second,b,a,RIVAL_BODY_SKATER);
    return 1;
}

int rival_body_tagger(const RivalBody *player,const float position[3],const float previous[3],
                      RivalBodyContact *hits)
{
    /* The three street taggers share an upright capsule, approximately
       2.4 to 15.3 units above the feet. */
    RivalBody tagger={.radius=2.36f,.low=2.4f,.high=15.3f};
    memcpy(tagger.pos,position,sizeof tagger.pos);
    memcpy(tagger.previous,previous ? previous:position,sizeof tagger.previous);
    if(!bodies_overlap(player,&tagger))return 0;
    add_contact(hits,player,&tagger,RIVAL_BODY_TAGGER);
    return 1;
}

static int resolve_heading(const RivalBodyContact *hit,int heading,int *mode,int *yaw,float *speed)
{
    if(!hit->kind)return 0;
    /* 0559ac classifies which way the donor is moving relative to the
       receiver. Its dot products only use their signs, so normalization
       is unnecessary. A central impact or a left/right brush replaces
       the three original joint groups. */
    heading=(unsigned)heading & 65535;
    float fx=-player_fsca_sin(heading),fz=-player_fsca_sin(heading+16384);
    const float *d=hit->separation,*v=hit->other_step;
    float approach=(d[0]+v[0])*v[0]+(d[1]+v[1])*v[1]+(d[2]+v[2])*v[2];
    float facing=fx*v[0]+fz*v[2];
    int reverse=approach<0.f ? facing<0.f:facing>0.f;
    int base=approach<0.f ? (reverse?9:3):(reverse?6:0);
    float across=d[0]*fz-d[2]*fx,along=d[0]*fx+d[2]*fz;
    /* A stationary or creeping donor produces a brush. Otherwise two
       barely touching centerlines could knock a skater off their feet.
       Use the movement threshold from the player's recoil handler. */
    const float moving=.462962955f;
    int side=hit->speed_sq<=moving*moving || (fabsf(across)>.5f*fabsf(along) && fabsf(across)>1.f);
    *mode=base+(side ? (across>0.f ? 1:2):0);
    float x=hit->previous_offset[0],z=hit->previous_offset[1];
    *yaw=reverse ? player_bam_atan2(-x,-z):player_bam_atan2(x,z);
    *speed=sqrtf(hit->speed_sq);
    return 1;
}

int rival_body_resolve_angles(const RivalBodyContact *hits,const int32_t angles[3],
                             int *mode,int *yaw,float *other_speed)
{
    return resolve_heading(hits,angles[1],mode,yaw,other_speed);
}

int rival_body_resolve(const RivalBodyContact *hits,const Player *p,int *mode,int *yaw,float *other_speed)
{
    if(!hits->kind)return 0;
    int heading=(int)lroundf(p->yaw*(65536.f/6.283185307f))-32768;
    return resolve_heading(hits,heading,mode,yaw,other_speed);
}
