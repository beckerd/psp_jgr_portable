/* Private type-17 movement (0875a0/08771c/087e10), its stride (0879c8/
   087bf4) and animation (088334). This controller runs at the existing
   30 Hz world tick, never draw rate. */
static void onishima_accelerate(Gang *g,float limit)
{
    if(g->speed<limit)g->speed+=g->par[P_ACC];
    if(g->speed>limit)g->speed=limit;
}
static int onishima_yaw(const Gang *g)
{return (int)lrintf(atan2f(g->dir[0],g->dir[2])*10430.378350470453f);}
static void onishima_face(Gang *g,int yaw)
{g->dir[0]=heli_sin(yaw);g->dir[2]=heli_cos(yaw);}
/* 06da4c on his angles: pitch and yaw each turn toward the vector's by at
   most the parameter +0x54. A vector shorter than 0.1 in x and z leaves
   them as they are. */
static int onishima_turn(const Gang *g,const float v[3],int *pitch,int yaw)
{
    int wanted[3]={*pitch,yaw,0},cap=(int)g->par[P_MAXTURN];
    heli_vector_angles(v,wanted);
    *pitch=heli_turn(*pitch,wanted[0],cap);
    return heli_turn(yaw,wanted[1],cap);
}
/* The call 08771c makes for the player's speed is the absolute value of
   player +0xdc. */
static float onishima_player_speed(const Gang *g)
{return g->combat?fabsf(g->combat->player_speed):0;}
enum { CHIEF_PENDING=1, CHIEF_HIT=2, CHIEF_FLOOR=4, CHIEF_WALL=8 };
/* 0879c8: before the state runs, take the place the last sweep allows.
   The first contact gives x and z, and y when a floor lies on the segment;
   a wall only sets 0x200, and with no floor at all he falls (0x80). His
   body then leans along the ground covered. */
static void onishima_publish_stride(Gang *g)
{
    unsigned queued=g->route_stride.flags;g->route_stride.flags=0;
    if(!(queued&CHIEF_PENDING))return;
    GangMember *m=g->m;const float *next=g->route_stride.next;
    if(queued&CHIEF_HIT) {
        g->flags&=~0x200;
        if(queued&CHIEF_WALL)g->flags|=0x200;
        if(queued&CHIEF_FLOOR){g->vy=next[1]-g->pos[1];g->flags&=~0x80;}
        else g->flags|=0x80;
    } else g->flags|=0x80;
    float delta[3]={next[0]-g->pos[0],next[1]-g->pos[1],next[2]-g->pos[2]};
    onishima_face(g,onishima_turn(g,delta,&m->chief.pitch,onishima_yaw(g)));
    memcpy(g->pos,next,sizeof g->pos);
    if(g->flags&0x80) {
        g->vy-=g->par[17];if(g->vy>0)g->vy=0;
        if(g->vy<-g->par[18])g->vy=-g->par[18];
        m->chief.pitch=0;
    }
    if(g->flags&0x200) {
        float *n=g->route_stride.normal;n[1]=0;
        float length=sqrtf(n[0]*n[0]+n[2]*n[2]);
        if(length>0){n[0]/=length;n[2]/=length;}
    }
}
/* 087bf4: ask for the segment from three above the feet to one below the
   place the state wants. Against a wall it starts five units off the wall. */
static void onishima_queue_stride(Gang *g,const float before[3])
{
    g->route_stride.flags=0;
    if((g->flags&0x80) || g->speed!=0 || g->vy!=0) {
        RivalTerrain h;float from[3]={before[0],before[1],before[2]};
        if(g->flags&0x200){from[0]+=g->route_stride.normal[0]*5.f;from[2]+=g->route_stride.normal[2]*5.f;}
        g->combat->police_terrain(g->combat->context,from,g->pos,0,&h);
        float *next=g->route_stride.next;memcpy(next,g->pos,sizeof g->pos);
        g->route_stride.flags=CHIEF_PENDING;
        if(h.hit) {
            next[0]=h.point[0];next[2]=h.point[2];g->route_stride.flags|=CHIEF_HIT;
            memcpy(g->route_stride.normal,h.normal,sizeof h.normal);
            if(h.wall)g->route_stride.flags|=CHIEF_WALL;
            if(h.floor){next[1]=h.point[1];g->route_stride.flags|=CHIEF_FLOOR;}
        }
    }
    /* The place others see stays the published one until the next tick. */
    memcpy(g->pos,before,sizeof g->pos);
}
/* 0875a0 (Taban: 0fa5c8): walk the planned ring, a node's centre and then the portal to
   the next node. The angles turned here are this step's only; the stride
   turns the published ones toward the ground actually covered. A step is
   not tested against the graph. Returns 0 once the last portal is behind
   (the centre of the last node is all that remains) and when the ring is
   used up; the tick that reaches the last centre stops him and still
   returns 1. */
static int chief_follow_route(Gang *g, const float shown[3])
{
    if(!g->graph || g->npath<=0 || !(g->pathi<g->npath || route_final_centre(g)))return 0;
    float point[3];route_point(g,point);
    float delta[3]={point[0]-g->pos[0],0,point[2]-g->pos[2]};
    float distance2=delta[0]*delta[0]+delta[2]*delta[2];
    /* 0875ec levels the copy of his angles before it turns them: on the
       ring the step is the whole speed along the ground, whatever lean the
       last stride left him (the straight approach, 08771c, keeps the lean). */
    int pitch=0,yaw=onishima_turn(g,delta,&pitch,onishima_yaw(g));
    if(graph_node_at(g->graph,shown)>=0)memcpy(g->lastnode,shown,12);
    g->pos[0]+=heli_sin(yaw)*g->speed;g->pos[1]+=g->vy;g->pos[2]+=heli_cos(yaw)*g->speed;
    if(distance2>g->speed*g->speed)return 1;
    if(g->pathi>=g->npath) { /* the last centre: the ring ends */
        g->node=g->route_node;g->npath=g->pathi=0;g->speed=0;return 1;
    }
    if(g->route_phase || !route_portal(g)) {
        g->node=g->route_node=g->path[g->pathi++];g->route_phase=0;
        return g->pathi<g->npath;
    }
    g->node=g->route_node;g->route_phase=1;
    return 1;
}
/* 08771c (Taban: 0fa744): head straight for the target. Returns the distance left, 0
   inside the arrival distance, -1 when the step would leave the graph
   (the angles keep what they have turned). After a wall he holds his
   angles for 15 ticks, the lean of the ground included, and a leaning
   body covers less ground. */
static float chief_approach(Gang *g, const float shown[3], int chasing_player)
{
    GangMember *m=g->m;const float *par=g->par;
    float delta[3]={g->target[0]-g->pos[0],0,g->target[2]-g->pos[2]};
    float distance=sqrtf(delta[0]*delta[0]+delta[2]*delta[2]);
    if(distance<par[chasing_player?11:10]) {
        float baseline=chasing_player?onishima_player_speed(g):0;
        g->speed=fmaxf(0,g->speed-par[P_DEC]);
        if(g->speed>baseline)g->speed=fmaxf(baseline,g->speed-par[P_DEC]);
    }
    if(distance<par[12])return 0;
    int yaw=onishima_yaw(g);
    if(m->chief.turn_wait>0)m->chief.turn_wait--;
    else if(g->flags&0x200) {
        int angles[3]={m->chief.pitch,yaw,0};
        float d[3]={shown[0]-m->chief.wall_pos[0],shown[1]-m->chief.wall_pos[1],shown[2]-m->chief.wall_pos[2]};
        if(sqrtf(d[0]*d[0]+d[1]*d[1]+d[2]*d[2])>2.f)solo_wall_turn(angles,g->route_stride.normal,1);
        else {solo_wall_turn(angles,g->route_stride.normal,m->chief.wall_choice);m->chief.wall_choice=!m->chief.wall_choice;}
        m->chief.turn_wait=15;memcpy(m->chief.wall_pos,shown,12);
        yaw=angles[1];
    } else yaw=onishima_turn(g,delta,&m->chief.pitch,yaw);
    onishima_face(g,yaw);
    float flat=heli_cos(m->chief.pitch);
    float next[3]={g->pos[0]+heli_sin(yaw)*flat*g->speed,g->pos[1]+g->vy,g->pos[2]+heli_cos(yaw)*flat*g->speed};
    if(g->state!=6) {
        int node=g->graph?graph_node_at(g->graph,next):-1;
        if(g->graph && node<0)return -1;
        memcpy(g->lastnode,shown,12);g->node=node;
    }
    memcpy(g->pos,next,12);
    return distance-g->speed;
}
static float onishima_approach(Gang *g)
{
    return chief_approach(g, g->pos, g->flags & 0x100000);
}

static int onishima_primary(const Gang *g)
{
    
#if JGR_PORTABLE_ASSETS
#include "source_data_onishima_primary.inc"
#else

#include "generated/source_data/onishima_primary.inc"

#endif

    int s=g->unit_state;if(s<0 || s>=18)return 15;
    if(s>=5 && s<=7) {
        float turn=fabsf(remainderf(g->m[0].yaw-g->m[0].chief.old_yaw,6.28318530718f));
        return g->speed>0 || (s==6 && turn>=182*(6.28318530718f/65536.f))?22:15;
    }
    return raw[s]<0?g->m[0].anim:raw[s];
}
static void onishima_animation(Gang *g)
{
    GangMember *m=g->m;int state=g->unit_state;
    if(m->chief.old_state!=state) {
        m->chief.old_motion=m->anim;m->chief.old_frame=m->frame;
        m->chief.blend=(state==0 || state==1 || state==3)?.8f:0;
        m->chief.old_state=state;m->frame=m->secondary_frame=0;
    } else if(m->chief.blend>0)m->chief.blend=fmaxf(0,m->chief.blend-.2f);
    m->anim=onishima_primary(g);m->overlay=-1;
    if(state>=5 && state<=7) {
        
#if JGR_PORTABLE_ASSETS
#include "source_data_onishima_overlay.inc"
#else

#include "generated/source_data/onishima_overlay.inc"

#endif

        m->overlay=overlays[!!m->chief.variant][state-5];
        /* 088c8c/088dec clamp using semantic 11/12, respectively. */
        unsigned duration=ONISHIMA_FRAMES[state==6?10:state==7?11:m->overlay];
        m->secondary_frame=fminf(m->secondary_frame+1,duration-1);
        if(state==7 && m->secondary_frame>=duration-1)g->unit_state=1;
    }
    if(m->anim==22 && g->speed>0 && m->chief.blend<=0) {
        float target=fminf(g->speed/PAR_ONISHIMA[P_MAXSPD],1);
        m->chief.gait+=fmaxf(-.1f,fminf(.1f,target-m->chief.gait));
        m->frame=m->chief.cycle_frame;
        m->chief.cycle_frame+=1;if(m->chief.cycle_frame>=ONISHIMA_FRAMES[22]-1.f)m->chief.cycle_frame-=ONISHIMA_FRAMES[22]-1.f;
    } else if(m->chief.blend<=0) {
        m->frame+=1;if(m->frame>=ONISHIMA_FRAMES[m->anim]-1.f)m->frame-=ONISHIMA_FRAMES[m->anim]-1.f;
    } else m->chief.gait=0;
    /* 088564/08879c select locomotion from actual displacement/turning. */
    if((state==0 || state==1) && m->chief.blend<=0) {
        int moving=g->speed>0 || m->yaw!=m->chief.old_yaw;
        g->unit_state=moving?1:0;
    }
}
