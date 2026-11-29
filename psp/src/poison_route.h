#ifndef JGR_POISON_ROUTE_H
#define JGR_POISON_ROUTE_H
#include "title_route.h"
#include "ctrl.h"
#include "game_controls.h"
#include <limits.h>
#include <math.h>
#include "player.h"
#include <string.h>

typedef struct {const char *mission,*prefix;unsigned set,character;} GangRoute;
static const GangRoute GANG_ROUTES[]={
    {"S1M03","love",0,11},
    {"S2M03","poison",0,10},
    {"S3M03","noise",0,12},
    {"S3M05","mask",1,15},
};
static inline const GangRoute *gang_route_find(const char *mission,unsigned set)
{
    if(mission)for(unsigned i=0;i<sizeof GANG_ROUTES/sizeof *GANG_ROUTES;i++)
        if(GANG_ROUTES[i].set==set && !strcmp(GANG_ROUTES[i].mission,mission))return GANG_ROUTES+i;
    return NULL;
}

/* Mode-3 relocation restores the authored angles/speed without resetting
   the live graffiti owner, health or the host controller's fractional clock. */
static inline void rival_recorded_start(Player *p,const float position[3],const int32_t angle[3],float speed)
{
    player_reposition(p,position);
    p->yaw=(angle[1]+32768)*(6.283185307f/65536.f);p->speed=speed;
    p->mirrored=0;p->spray_variant=0;p->pose_valid=0;p->logical_motion=0;p->frame=0;
    p->visual_valid=1;memcpy(p->visual_angles,angle,sizeof p->visual_angles);
    p->overlay_motion=-1;p->overlay_blend=0;
    player_cam_reset(p);
}
/* The original mode-3 controller owns waits, tags and transitions. Its
   deterministic escape performance uses completed original world/pose/effect
   samples, as the Garam demos do. No collision rebuild may alter this route. */
static inline int gang_route_validate(const TitleRoute *route,const CtrlSub *set,int member,unsigned character)
{
    if(!route->image || !route->has_water_point || route->character!=character ||
       !set || (unsigned)member>=3 || member>=set->ntab || set->nseg[member]!=3)return 0;
    unsigned total=0;
    for(int part=0;part<3;part++) {
        const CtrlSeg *seg=set->segs[member]+part;
        if(seg->stream<0 || seg->stream>=set->nstream || seg->flags!=(part==2 ? 3u:1u))return 0;
        const CtrlStream *stream=set->streams+seg->stream;
        if(stream->chr!=character || stream->nrec<2 || route->section[part]!=total)return 0;
        unsigned ticks=0;
        for(int i=0;i<stream->nrec-1;i++)ticks+=(stream->rec[i*4]&127)+1;
        if(!ticks)return 0;
        total+=ticks-1; /* controller advances before its first child update */
    }
    return total==route->count;
}
static inline int poison_route_validate(const TitleRoute *route,const CtrlSub *set,int member)
{return gang_route_validate(route,set,member,10);}
static inline void recorded_rival_movement(Player *p,const TitleSample *s)
{
    p->px=p->x;p->py=p->y;p->pz=p->z;
    p->x=s->pos[0];p->y=s->pos[1];p->z=s->pos[2];
    p->yaw=(s->effects.travel_angles[1]+32768)*(6.283185307f/65536.f);
    p->state=s->state;p->grinding=s->state==3;p->onground=s->state==1 || p->grinding;
    p->speed=s->effects.speed;p->logical_motion=s->effects.motion;
    p->frame=s->effects.frame;p->motion_flags=s->effects.flags;p->spray_variant=s->spray_variant;
    p->mirrored=s->effects.mirrored;p->grind_pose=s->effects.grind_pose;
    p->dash_held=s->effects.dash;p->boost=s->effects.boost;
    p->visual_valid=1;memcpy(p->visual_angles,s->angle,sizeof s->angle);
    p->logic_tick=s->tick;
}
static inline int recorded_rival_apply(TitleRoute *route,int section,unsigned tick,Player *p,const Chars *bank,int model,CharPose *tag_pose,int32_t travel_angles[3])
{
    unsigned sections=route->section[2]>route->section[1] ? 3:2;
    if((unsigned)section>=sections)return 0;
    unsigned first=route->section[section],end=(unsigned)section+1<sections ? route->section[section+1]:route->count;
    if(tick>=end-first)return 0;
    TitleSample sample;
    if(!title_route_sample(route,first+tick,0,&sample) || sample.part!=(unsigned)section || sample.tick!=tick+1)return 0;
    recorded_rival_movement(p,&sample);
    if(travel_angles)memcpy(travel_angles,sample.effects.travel_angles,sizeof sample.effects.travel_angles);
    if(tag_pose)memcpy(tag_pose,sample.pose,sizeof sample.pose);
    memcpy(p->pose,sample.pose,sizeof sample.pose);
    /* The actor/effect hierarchy uses the already resolved PLAY channels.
       The painted tag separately retains source channel presence. */
    for(int j=0;j<20;j++)p->pose[j].keyed=7;
    p->pose_valid=1;p->pose_bank=bank;p->pose_model=model;
    player_rival_recorded_contact_tick(p);
    memcpy(p->shallow_point,sample.water_point,sizeof p->shallow_point);
    player_effects_tick(p,&sample.effects);
    return 1;
}
typedef struct {
    unsigned support,support_motion_start,motion_start,restored;
    unsigned seed,support_seed,grind_ticks,support_grind_ticks;
    int state,motion,boost;
    float speed;
    CtrlPlay input;
} RivalRouteHistory;

/* The route stores the completed movements and contacts. Preserve the shared
   +8c0 trick/voice sequence so a subsequent LIVE rail entry picks its pose
   with the same seed. Each call at 01ae30 multiplies by 259 modulo 65536. */
static inline void rival_route_observe(RivalRouteHistory *h,const Player *p)
{
    const int motion=p->logical_motion;
    if(p->logic_tick==1) {
        h->seed=1;h->grind_ticks=0;
    } else {
        unsigned draws=0;
        if(p->grinding && h->state!=3) {
            h->grind_ticks=0;draws++; /* 020924: select among six poses */
        } else if(h->state==3 && motion!=70 && motion!=74) {
            /* 020c84 -> 05cc8c. Landing and losing the rail skip control. */
            if(++h->grind_ticks==30)draws++;
        }
        if(p->state==2 && (h->state!=2 || h->motion==0)) {
            if(motion>=56 && motion<=61)draws+=2; /* trick pose + voice */
            else if(motion==62 || motion==65 || motion==68 || motion==71 ||
                    motion==17 || motion==48 || motion==49 || motion==53 || motion==54 ||
                    (h->state==3 && motion>=23 && motion<=44 &&
                     (motion==h->motion+1 || motion==h->motion+2)))draws++;
        }
        /* 01d2a0/368 and 06d244/300 keep locomotion active while applying
           an impact overlay. Their speed change identifies the voice. The
           preceding and completed projections can differ by a float ULP. */
        if(p->state==h->state && h->speed>0.f &&
           (p->state==2 || (p->state==1 && h->boost>1 && !p->boost))) {
            float impact_speed=h->speed*(p->state==1 ? .5f:.3f);
            if(fabsf(p->speed-impact_speed)<=p->speed*0x1p-22f)draws++;
        }
        while(draws--)h->seed=(h->seed*259u)&65535u;
    }
    if(p->logic_tick==1 || h->motion!=motion)h->motion_start=p->logic_tick;
    h->motion=motion;h->state=p->state;h->speed=p->speed;h->boost=p->boost;
    if(p->logic_tick==1 || p->state==1 || p->grinding) {
        h->support=p->logic_tick;h->support_motion_start=h->motion_start;h->restored=0;
        h->support_seed=h->seed;h->support_grind_ticks=h->grind_ticks;
    }
}
/* Once 0278c0 credits a tag its input record stops. Restore only the
   interrupted movement callback. While the final tag is revealing, spread
   the previous flight's control steps across those 32 game ticks. */
static inline int rival_recorded_release(TitleRoute *route,int section,Player *p,
                                         const Collision *col,const CtrlPlay *controls,
                                         RivalRouteHistory *h,unsigned budget)
{
    unsigned first=route->section[section],last=p->logic_tick;
    if(!h->support || !controls->s || h->support>last)return 0;
    TitleSample s;
    unsigned cursor=h->restored ? h->restored:h->support;
    if(!title_route_chase_movement(route,first+cursor-1,&s))return 0;
    recorded_rival_movement(p,&s);
    p->cam_yaw=player_bam_atan2(s.camera.forward[0],s.camera.forward[2])*(6.283185307f/65536.f);
    if(!h->restored) {
        player_rival_resume_support(p,col,s.effects.travel_angles,h->support-h->support_motion_start+1);
        p->rnd=h->support_seed;p->grind_voice_ticks=h->support_grind_ticks;
        if(cursor<last){
            ctrl_play_start(&h->input,controls->s);
            /* Skip whole runs up to the last support. The parent controller
               has already consumed the first tick of the first record. */
            for(unsigned skip=cursor;skip;){
                unsigned repeats=(unsigned)h->input.repeat;
                if(skip<=repeats){h->input.repeat-=(int)skip;break;}
                skip-=repeats+1;h->input.repeat=0;
                if(!ctrl_play_tick(&h->input))return 0;
            }
        }
    }
    while(cursor<last && budget--){
        if(!ctrl_play_tick(&h->input) || !title_route_chase_movement(route,first+cursor,&s))return 0;
        float ax,ay;unsigned buttons;ctrl_play_input(&h->input,&ax,&ay,&buttons);
        player_rival_restore_tick(p,col,ax,ay,buttons,buttons & ~h->input.prev);
        recorded_rival_movement(p,&s);
        p->cam_yaw=player_bam_atan2(s.camera.forward[0],s.camera.forward[2])*(6.283185307f/65536.f);
        cursor++;
    }
    h->restored=cursor;
    if(cursor==last){p->rnd=h->seed;p->grind_voice_ticks=h->grind_ticks;}
    return 1;
}
static inline int poison_route_apply(TitleRoute *route,int section,unsigned tick,Player *p,const Chars *bank,CharPose *tag_pose)
{return recorded_rival_apply(route,section,tick,p,bank,13,tag_pose,NULL);}
#endif
