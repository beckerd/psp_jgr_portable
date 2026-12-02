/* PatCar (group type 11): the production route, action, unit and body code
   of patcar_drive.inc with the production trigger predicates and render
   selector. The level is a host plane unless prepared assets are given. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "game_trace.h"
#include "patcar_animation.h"
#include "charpose.h"
#include "pose_sample.h"
#include "collide.h"
float player_fsca_sin(int angle)
{return (float)sin((double)(angle&65535)*(6.283185307179586/65536.0));}
static float heli_sin(int a){return player_fsca_sin(a);}
static float heli_cos(int a);
static int heli_turn(int a,int b,int cap);
static int heli_atan(float y,float x);
static void heli_vector_angles(const float *v,int *a);
float gang_riot_frame(const GangMember *m){assert(0);return 0;}
#include "helpers.inc"
#include "production.inc"

static Chars bank;
static int car_model;
static signed char binding[16];
static unsigned checked;

/* A floor plane, optionally ending at +x with an optional lower floor
   beyond, and an optional wall across x. */
typedef struct {float floor;int walled,edged,stepped;float wall,edge,lower;unsigned calls;float longest;} World;
static World world;
static GangCombat combat;
static unsigned parent;
static float player[3]={1e6f,0.f,1e6f};
static int impact_calls,impact_result;
static float impact_corners[8][3],impact_centre[3];

static void plane(void *context,const float *a,const float *b,RivalTerrain *out)
{
    World *w=context;memset(out,0,sizeof *out);w->calls++;
    float length=sqrtf((b[0]-a[0])*(b[0]-a[0])+(b[1]-a[1])*(b[1]-a[1])+(b[2]-a[2])*(b[2]-a[2]));
    if(length>w->longest)w->longest=length;
    float wall=2.f,floor=2.f;
    if(w->walled && (a[0]<w->wall)!=(b[0]<w->wall))wall=(w->wall-a[0])/(b[0]-a[0]);
    if(a[1]>=w->floor && b[1]<w->floor) {
        float t=(a[1]-w->floor)/(a[1]-b[1]);
        if(!w->edged || a[0]+(b[0]-a[0])*t<=w->edge)floor=t;
    }
    if(floor>1.f && w->stepped && a[1]>=w->lower && b[1]<w->lower) {
        float t=(a[1]-w->lower)/(a[1]-b[1]);
        if(a[0]+(b[0]-a[0])*t>w->edge)floor=t;
    }
    if(wall>1.f && floor>1.f)return;
    float t=wall<floor ? wall:floor;
    out->hit=1;for(int i=0;i<3;i++)out->point[i]=a[i]+(b[i]-a[i])*t;
    if(wall<floor){out->wall=1;out->normal[0]=a[0]<w->wall ? -1.f:1.f;out->floor=floor<=1.f;}
    else {out->normal[1]=1.f;out->floor=1;}
    out->height=out->point[1];
}
static int impact(void *context,const float corners[8][3],const float centre[3],const float previous[3])
{
    impact_calls++;memcpy(impact_corners,corners,sizeof impact_corners);memcpy(impact_centre,centre,12);
    return impact_result;
}
static void reset(void)
{
    memset(&world,0,sizeof world);world.floor=160.f;memset(&combat,0,sizeof combat);
    combat.context=&world;combat.patcar_terrain=plane;combat.patcar_impact=impact;
    parent=0;player[0]=player[2]=1e6f;player[1]=0.f;impact_calls=impact_result=0;
}
static void clips(void)
{
    unsigned short frames[16];const JgcChar *ch=bank.chars+car_model;
    for(int state=0;state<16;state++)frames[state]=(unsigned short)bank.motions[ch->motion0+patcar_motion(state,binding)].nframes;
    gang_patcar_clips(frames);
}
static unsigned clip(int state)
{return bank.motions[bank.chars[car_model].motion0+patcar_motion(state,binding)].nframes;}
/* gang_tick: a retired group goes inactive before its child runs. */
static void tick(Gang *g)
{
    if(!g->active)return;
    if(g->flags&0x20){g->active=0;return;}
    mover_tick(g,player,0,NULL,NULL);memcpy(g->pprev,player,12);g->have_prev=1;
}
static Gang spawn(const float (*route)[3],const float *speeds,const int *actions,int count)
{
    static const float nowhere[8]={9e5f,9e5f,9e5f,9.1e5f,9.1e5f,9e5f,9.1e5f,9.1e5f};
    Gang g;gang_spawn_mover(&g,11,route,speeds,actions,count,0,nowhere);
    g.combat=&combat;g.parent_flags=&parent;
    return g;
}
static void start(Gang *g)
{
    unsigned calls=world.calls;
    for(int i=0;i<5;i++){tick(g);assert(g->state==1 && gang_mover_hidden(g) && (g->flags&0x101)==0x101);}
    assert(world.calls==calls && g->unit_state==0 && !g->m[0].patcar.body); /* a waiting car costs no probe and has no body */
    g->flags|=0x1000;tick(g); /* event 1 */
    assert(g->state==2 && !(g->flags&0x1101) && g->speed==g->wp_speed[0] && (parent&1));
    tick(g);tick(g);assert(g->unit_state==13 && !gang_mover_hidden(g));
}
static float displayed(const Gang *g)
{
    int motion=patcar_motion(g->unit_state,binding);
    return gang_render_frame(g,g->m,motion,&bank,car_model);
}
static float step(Gang *g)
{
    float before[3];memcpy(before,g->pos,12);tick(g);
    float dx=g->pos[0]-before[0],dz=g->pos[2]-before[2];
    return sqrtf(dx*dx+dz*dz);
}
static int yaw_of(const Gang *g){return (int16_t)g->m[0].patcar.angles[1];}
static int visual_of(const Gang *g){return (int16_t)g->m[0].patcar.visual_yaw;}

/* 072f30: no jump at an entry, a ramped turn rate, entry speeds reached by
   the two rates of 1b8ad0, and one level probe per moving tick. */
static void route_following(void)
{
    static const float route[4][3]={{0,160,0},{0,160,300},{300,160,300},{300,160,900}};
    static const float speeds[4]={2,4,4,1};static const int actions[4]={0,0,0,0};
    reset();Gang g=spawn(route,speeds,actions,4);start(&g);
    unsigned calls=world.calls;int ticks=0,entry=g.wpi,ramp=0,braked=0;float held=0.f;
    while(g.wpi!=0 && ticks<2000) {
        float speed=g.speed,brake=g.m[0].patcar.brake_distance;int heading=yaw_of(&g),before=g.wpi;
        float dx=g.wp[g.wpi][0]-g.pos[0],dz=g.wp[g.wpi][2]-g.pos[2],distance=sqrtf(dx*dx+dz*dz);
        float moved=step(&g);ticks++;
        /* The car is placed by the sweep, never by the entry. */
        assert(moved<=fmaxf(speed,g.speed)*1.001f+.01f && fabsf(g.pos[1]-160.f)<.01f);
        int turned=abs((int16_t)(yaw_of(&g)-heading));
        assert(turned<=0x0aaa+1);
        if(g.wpi!=before){assert(distance<10.f+speed*2.f);if(entry==3 && g.speed<speed)braked++;entry=g.wpi;ramp=0;continue;}
        if(entry==2 && ramp<8){ramp++;assert(turned<=0x40*(ramp+1));} /* 0x40 a frame from rest */
        if(entry==1 && speed<4.f)assert(fabsf(g.speed-fminf(4.f,speed+0.0617283992f))<1e-5f);
        if(entry==3) {
            if(distance>brake+4.f){assert(g.speed==4.f);held=distance;}
            else if(g.speed<speed){assert(fabsf(speed-g.speed-0.154320985f)<1e-5f || g.speed==1.f);braked++;}
            assert(g.speed>=1.f);
        }
        checked++;
    }
    /* 073164 measures the braking distance to the entry itself and the car
       arrives ten units before it, so it arrives above the entry speed. */
    assert(g.wpi==0 && ticks<2000 && braked>=10 && held>49.f && held<60.f);
    assert(fabsf(g.speed-(4.f-(float)braked*0.154320985f))<1e-3f && g.speed>1.f);
    assert(world.calls-calls==(unsigned)ticks && world.longest<16.f);
}
/* 080c10 / 081454: a turn action latches its clip range and holds the root;
   action 11 hands the root back over the return clip. */
static void turn_clips(void)
{
    static const float ends[8]={10,10,13,13,16,16,21,21};
    static const int offsets[8]={0x2000,-0x2000,0x3000,-0x3000,0x4000,-0x4000,0x6000,-0x6000};
    for(int action=1;action<=8;action++) {
        float route[5][3]={{0,160,0},{0,160,200},{action&1 ? 300.f:-300.f,160,200},{action&1 ? 300.f:-300.f,160,500},{0,160,500}};
        static const float speeds[5]={2,2,2,2,2};int actions[5]={0,action,11,0,0};
        reset();Gang g=spawn(route,speeds,actions,5);start(&g);
        while(g.wpi==1)tick(&g);
        int state=action&1 ? 14:15,held=visual_of(&g);
        assert(g.unit_state==state && g.m[0].patcar.turn_action==action && (g.flags&0x800000));
        assert(g.m[0].patcar.turn_offset==offsets[action-1] && g.m[0].frame==0.f);
        int ticks=0;
        while(g.wpi==2) {
            tick(&g);ticks++;if(g.wpi!=2)break;
            /* A later entry or a skipped draw changes neither the range nor the root. */
            assert(g.unit_state==state && visual_of(&g)==held && !gang_render_resets_motion(&g));
            assert(g.m[0].frame==fminf((float)ticks,ends[action-1]));
            float frame=g.m[0].frame;int motion=g.m[0].motion;
            assert(displayed(&g)==frame && displayed(&g)==frame && g.m[0].frame==frame && g.m[0].motion==motion);
            assert(fabsf(g.m[0].yaw-(float)held*9.58737992e-5f)<1e-6f);checked++;
        }
        assert(ticks>40 && abs((int16_t)(yaw_of(&g)-held))>0x3000);
        int back=action&1 ? 11:12;
        assert(g.unit_state==back && !(g.flags&0x800000) && visual_of(&g)==(int16_t)(held+offsets[action-1]));
        for(unsigned i=0;i<clip(back)+2;i++)tick(&g);
        assert(g.unit_state==13 && visual_of(&g)==yaw_of(&g));
    }
    /* A second turn action does not restart a running turn. */
    static const float route[3][3]={{0,160,0},{0,160,200},{0,160,900}};
    static const float speeds[3]={2,2,2};static const int actions[3]={0,5,0};
    reset();Gang g=spawn(route,speeds,actions,3);start(&g);
    while(g.wpi==1)tick(&g);
    for(int i=0;i<12;i++)tick(&g);
    g.action=6;tick(&g);
    assert(g.unit_state==14 && g.m[0].patcar.turn_action==5 && g.m[0].frame==13.f);
}
/* 080cd0 / 080ee0 / 081110: the route ends. The car coasts through its
   clip, brakes, parks, tells its parent and stops costing anything. */
static void route_ends(void)
{
    for(int action=9;action<=15;action++) {
        if(action==11 || action==12 || action==14)continue;
        static const float route[3][3]={{0,160,0},{0,160,200},{300,160,200}};
        static const float speeds[3]={2,2,2};int actions[3]={0,action,0};
        reset();Gang g=spawn(route,speeds,actions,3);start(&g);
        while(g.wpi==1)tick(&g);
        int heading=yaw_of(&g),visual=visual_of(&g),ticks=0;float travelled=0.f;
        assert(g.flags&0x10000);
        if(action<=10)assert(g.unit_state==(action==9 ? 14:15) && (g.flags&0x800000));
        if(action==13)assert(g.unit_state==2);
        while(!((g.flags&0x80000) && g.speed==0.f) && ticks<400) {
            float speed=g.speed;travelled+=step(&g);ticks++;
            assert(g.state==3 && g.wpi==2 && g.speed<=speed && abs((int16_t)(yaw_of(&g)-heading))<3);
        }
        assert(ticks<400 && travelled>10.f && travelled<80.f && !(parent&2));
        tick(&g);assert(parent&2); /* the route task reports the unit's parked bit a frame later */
        if(action==9)assert(g.unit_state==8 && visual_of(&g)==(int16_t)(visual+0x6000));
        if(action==10)assert(g.unit_state==7 && visual_of(&g)==(int16_t)(visual-0x6000));
        if(action==13)assert(g.unit_state==2 && g.m[0].frame==(float)(clip(2)-1));
        /* Parked: no probe, no body, no movement, the clip holds. */
        unsigned calls=world.calls;float pos[3],frame=g.m[0].frame;memcpy(pos,g.pos,12);
        player[0]=g.pos[0];player[1]=g.pos[1];player[2]=g.pos[2];
        for(int i=0;i<60;i++)tick(&g);
        assert(world.calls==calls && !memcmp(pos,g.pos,12) && !impact_calls && !g.m[0].patcar.body);
        /* Action 15 parks in the driving state, whose loop keeps running. */
        if(action==15)assert(g.unit_state==13 && displayed(&g)==g.m[0].frame);
        else assert(g.m[0].frame==frame && displayed(&g)==frame);
        checked++;
    }
    /* Record 19 of the Kogane set: action 14 on entry zero latches the stop
       before the trigger is ever asked. The car never appears. */
    static const float route[2][3]={{0,160,0},{0,160,200}};
    static const float speeds[2]={2,2};static const int actions[2]={14,13};
    reset();Gang g=spawn(route,speeds,actions,2);
    for(int i=0;i<300;i++){g.flags|=0x1000;tick(&g);}
    assert(g.active && (g.flags&0x101)==0x101 && gang_mover_hidden(&g) && g.state==3 && !world.calls && !(parent&1));
    assert(g.pos[0]==0.f && g.pos[2]==0.f && !g.m[0].patcar.body);
}
/* 07f2dc / 07f664: a wall contact stops the route, turns the car back and
   halves its speed; without a floor the car falls and, in the port, retires. */
static void level_contact(void)
{
    static const float route[2][3]={{0,160,0},{600,160,0}};
    static const float speeds[2]={3,3};static const int actions[2]={0,0};
    reset();world.walled=1;world.wall=200.f;
    Gang g=spawn(route,speeds,actions,2);start(&g);
    int ticks=0,bumped=0;float furthest=0.f;
    while(!((g.flags&0x80000) && g.speed==0.f) && ticks<600) {
        tick(&g);ticks++;if(g.flags&0x200)bumped=1;
        if(g.pos[0]>furthest)furthest=g.pos[0];
    }
    /* With only a wall in the list 07f2dc still moves the car to its planned
       point: one step past the wall for a frame, then back and to rest. */
    assert(ticks<600 && bumped && furthest<=200.f+3.f*1.34f && g.pos[0]<200.f && g.pos[0]>150.f);
    tick(&g);assert(g.unit_state==2 && g.action==13 && (parent&2) && fabsf(g.pos[1]-160.f)<.01f);
    reset();world.edged=1;world.edge=200.f;
    g=spawn(route,speeds,actions,2);start(&g);
    ticks=0;int air=0;unsigned calls=world.calls;
    while(g.active && ticks<600) {
        float y=g.pos[1];tick(&g);ticks++;
        if(g.flags&0x80){air++;assert(g.pos[1]<y || !g.active || air==1);}
    }
    assert(!g.active && air>=99 && air<=104 && g.pos[1]<160.f-1500.f && world.longest<45.f);
    assert(world.calls-calls<=(unsigned)ticks);
}
/* 080df8: action 12 takes the car over a drop at its speed, changes the
   unit once it has been in the air for more than three frames, and brakes
   at three times the rate after the landing. No patrol car route asks for
   it; the handler is shared with the other route vehicles' tables. */
static void jump(void)
{
    static const float route[3][3]={{0,160,0},{150,160,0},{600,160,0}};
    static const float speeds[3]={3,3,3};static const int actions[3]={0,12,0};
    reset();world.edged=1;world.edge=200.f;world.stepped=1;world.lower=120.f;
    Gang g=spawn(route,speeds,actions,3);start(&g);
    int ticks=0,air=0,landed=0,braked=0;
    while(!((g.flags&0x80000) && g.speed==0.f) && ticks<600) {
        float speed=g.speed;
        tick(&g);ticks++;
        if(g.flags&0x80) {
            air++;assert(!landed && g.speed==3.f && g.action==12 && g.state==3);
            assert(g.unit_state==(air>3 ? 3:13));
        } else if(air && !landed) {
            landed=ticks;
            assert(g.unit_state==4 && g.vy==.2f && fabsf(g.pos[1]-120.f)<.01f && g.speed==3.f && g.pos[0]>200.f);
        } else if(landed) {
            assert(g.unit_state==4 && fabsf(g.pos[1]-120.f)<.01f);
            if(speed>0.f){assert(fabsf(g.speed-fmaxf(0.f,speed-3.f*0.154320985f))<1e-5f);braked++;}
        } else assert(g.unit_state==13 && g.speed==3.f && fabsf(g.pos[1]-160.f)<.01f);
        checked++;
    }
    assert(ticks<600 && air>8 && landed && braked==7 && g.m[0].patcar.airborne==0);
    tick(&g);assert(parent&2);
    unsigned calls=world.calls;float rest[3];memcpy(rest,g.pos,12);
    for(int i=0;i<20;i++)tick(&g);
    assert(world.calls==calls && !memcmp(rest,g.pos,12) && !g.m[0].patcar.body);
    /* Action 16 only starts a sample; the route word is cleared. */
    static const int siren[3]={0,16,0};
    reset();g=spawn(route,speeds,siren,3);start(&g);
    int seen=0;
    for(int i=0;i<120;i++){int entry=g.wpi;tick(&g);if(entry==1 && g.wpi==2){seen=1;assert(g.action==0 && g.unit_state==13 && g.state==2);}}
    assert(seen && g.speed==3.f && g.unit_state==13);
}
/* 0b6f24 registration and the 0812b4 answer between two cars. */
static void crash_pair(Gang *cars,int ticks)
{
    for(int t=0;t<ticks;t++) {
        for(int i=0;i<2;i++)tick(cars+i);
        gang_patcar_contacts(cars,2);
        if(cars[0].m[0].patcar.contact || cars[1].m[0].patcar.contact)return;
    }
    assert(0);
}
static void settle(Gang *cars)
{
    for(int t=0;t<400;t++) {
        for(int i=0;i<2;i++)tick(cars+i);
        gang_patcar_contacts(cars,2);
    }
    for(int i=0;i<2;i++)assert((cars[i].flags&0x80000) && cars[i].speed==0.f && cars[i].action==14 && cars[i].state==3);
}
static void bodies(void)
{
    static const float speeds[2]={2,2};static const int actions[2]={0,0};
    /* The box follows the car: 19.8 by 45.2 by 12.9 around a centre 11.4 behind the origin. */
    static const float north[2][3]={{0,160,0},{0,160,900}};
    reset();impact_result=0;Gang g=spawn(north,speeds,actions,2);start(&g);
    for(int i=0;i<10;i++)tick(&g);
    assert(!impact_calls && g.m[0].patcar.body);
    player[0]=g.pos[0]+5.f;player[1]=g.pos[1];player[2]=g.pos[2]-11.f;
    tick(&g);assert(impact_calls==1);
    float low[3]={1e9f,1e9f,1e9f},high[3]={-1e9f,-1e9f,-1e9f};
    for(int i=0;i<8;i++)for(int j=0;j<3;j++){low[j]=fminf(low[j],impact_corners[i][j]);high[j]=fmaxf(high[j],impact_corners[i][j]);}
    assert(fabsf(low[0]-(g.pos[0]-9.9f))<.01f && fabsf(high[0]-(g.pos[0]+9.9f))<.01f);
    assert(fabsf(low[1]-(g.pos[1]-.0578f))<.01f && fabsf(high[1]-(g.pos[1]+12.8864f))<.01f);
    assert(fabsf(low[2]-(g.pos[2]-36.799f))<.01f && fabsf(high[2]-(g.pos[2]+8.4135f))<.01f);
    assert(fabsf(impact_centre[2]-(g.pos[2]-11.4074f))<.01f && impact_centre[0]==g.pos[0]);
    player[0]=g.pos[0]+80.f;tick(&g);assert(impact_calls==1); /* out of reach: no test at all */
    /* A touched car does not take its heading from that frame's movement. */
    static const float corner[3][3]={{0,160,0},{0,160,100},{300,160,100}};
    static const float three[3]={2,2,2};static const int none[3]={0,0,0};
    reset();g=spawn(corner,three,none,3);start(&g);
    while(g.wpi==1)tick(&g);
    for(int i=0;i<6;i++)tick(&g);
    int heading=yaw_of(&g);tick(&g);assert(yaw_of(&g)!=heading);
    impact_result=1;player[0]=g.pos[0];player[1]=g.pos[1];player[2]=g.pos[2];
    tick(&g);heading=yaw_of(&g);tick(&g);assert(yaw_of(&g)==heading && impact_calls>=2);
    impact_result=0;tick(&g);tick(&g);assert(yaw_of(&g)!=heading);

    /* Equal speeds head on: 0.7 * (own move + away * mean speed) is zero. */
    static const float east[2][3]={{0,160,0},{900,160,0}},west[2][3]={{400,160,0},{-500,160,0}};
    reset();Gang cars[2];cars[0]=spawn(east,speeds,actions,2);cars[1]=spawn(west,speeds,actions,2);
    start(cars);start(cars+1);crash_pair(cars,200);
    assert(cars[0].m[0].patcar.contact==cars[1].m[0].patcar.serial && cars[1].m[0].patcar.contact==cars[0].m[0].patcar.serial);
    assert(cars[1].pos[0]-cars[0].pos[0]<17.f && cars[1].pos[0]-cars[0].pos[0]>10.f);
    for(int i=0;i<2;i++)tick(cars+i);
    gang_patcar_contacts(cars,2);
    for(int i=0;i<2;i++) {
        /* The route state of the crash frame still adds one acceleration step. */
        assert(cars[i].action==14 && cars[i].speed<.07f && cars[i].unit_state==2 && cars[i].m[0].patcar.crash_state==2);
        assert(cars[i].m[0].patcar.last_contact==cars[1-i].m[0].patcar.serial && !cars[i].m[0].patcar.contact);
    }
    settle(cars);checked++;
    /* Caught from behind: the slow car is thrown forward, the fast one keeps a little. */
    static const float lead[2][3]={{120,160,0},{900,160,0}};static const float fast[2]={4,4},slow[2]={1,1};
    reset();cars[0]=spawn(east,fast,actions,2);cars[1]=spawn(lead,slow,actions,2);
    start(cars);start(cars+1);crash_pair(cars,200);
    for(int i=0;i<2;i++)tick(cars+i);
    /* 0.7 * (4 - 2.5) and 0.7 * (1 + 2.5); the faster car's route state adds one step. */
    assert(fabsf(cars[0].m[0].patcar.push[0]-1.05f)<.01f && fabsf(cars[1].m[0].patcar.push[0]-2.45f)<.01f);
    assert(fabsf(cars[0].speed-1.05f-0.0617283992f)<.01f && fabsf(cars[1].speed-2.45f)<.01f);
    assert(cars[0].m[0].patcar.side==0 && cars[1].m[0].patcar.side==1);
    assert(cars[0].m[0].patcar.crash_state==2 && cars[1].m[0].patcar.crash_state==2);
    assert(abs(yaw_of(cars)-0x4000)<64 && abs(yaw_of(cars+1)-0x4000)<64);
    gang_patcar_contacts(cars,2);settle(cars);assert(cars[1].pos[0]>cars[0].pos[0]+40.f);checked++;
    /* Struck in the side: 081220 picks the clip by the side the partner is on. */
    for(int mirror=0;mirror<2;mirror++) {
        float from=mirror ? 300.f:-100.f,to=mirror ? -600.f:800.f;
        float across[2][3]={{from,160,100},{to,160,100}};static const float up[2][3]={{100,160,-80},{100,160,900}};
        reset();cars[0]=spawn(across,speeds,actions,2);cars[1]=spawn(up,speeds,actions,2);
        start(cars);start(cars+1);crash_pair(cars,300);
        for(int i=0;i<2;i++)tick(cars+i);
        assert(cars[1].action==14 && cars[1].m[0].patcar.crash_state==(mirror ? 6:5) && cars[1].unit_state==(mirror ? 6:5));
        gang_patcar_contacts(cars,2);settle(cars);checked++;
    }
}
/* 06ec70 / 06eda4: type 2 fires on either crossing, type 3 only with
   (edge x move).y >= 0. Record 20 of the Kogane set runs north along x -368. */
static void edge_trigger(void)
{
    static const float route[2][3]={{0,160,0},{0,160,200}};
    static const float speeds[2]={2,2};static const int actions[2]={0,0};
    static const float edge[8]={-368,342,-368,442,-368,342,-368,442};
    for(int type=2;type<=3;type++)for(int east=0;east<2;east++) {
        reset();Gang g;gang_spawn_mover(&g,11,route,speeds,actions,2,type,edge);
        g.combat=&combat;g.parent_flags=&parent;
        player[0]=east ? -380.f:-350.f;player[1]=160.f;player[2]=390.f;
        tick(&g);tick(&g);assert(g.state==1);
        player[0]=east ? -350.f:-380.f;tick(&g);
        assert((g.state==2)==(type==2 || east));
        /* Past the end of the edge nothing fires. */
        reset();gang_spawn_mover(&g,11,route,speeds,actions,2,type,edge);g.combat=&combat;
        player[0]=-380.f;player[2]=460.f;tick(&g);tick(&g);player[0]=-350.f;tick(&g);assert(g.state==1);
    }
}
static void selector(void)
{
    for(int state=2;state<=12;state++) {
        Gang g={.mode=3,.kind=11,.unit_state=state};g.m[0].frame=10000.f;
        assert(displayed(&g)==(float)(clip(state)-1));
    }
    for(int mode=0;mode<=10;mode++)for(int kind=0;kind<=32;kind++) {
        Gang g={.mode=mode,.kind=kind};
        int legacy=!gang_source_member(&g) && mode!=1 && mode!=2 && mode!=7 && mode!=8 && mode!=4 && mode!=9 && mode!=6 && mode!=5;
        assert(gang_render_resets_motion(&g)==(legacy && !(mode==3 && kind==11)));
    }
}
static void all(void)
{clips();route_following();turn_clips();route_ends();level_contact();jump();bodies();edge_trigger();selector();}

static unsigned char *readfile(const char *path,long *size)
{
    FILE *f=fopen(path,"rb");assert(f);assert(!fseek(f,0,SEEK_END));
    long n=ftell(f);assert(n>0);rewind(f);unsigned char *p=malloc(n);assert(p);
    assert(fread(p,1,n,f)==(size_t)n);fclose(f);if(size)*size=n;return p;
}
/* The turn clip really is held at its range end, not wrapped to its start. */
static void real_poses(void)
{
    const JgcChar *ch=bank.chars+car_model;assert(ch->nbones==8);
    for(int action=1;action<=8;action++) {
        float route[3][3]={{0,160,0},{0,160,200},{action&1 ? 900.f:-900.f,160,200}};
        static const float speeds[3]={2,2,2};int actions[3]={0,action,0};
        reset();Gang g=spawn(route,speeds,actions,3);start(&g);
        while(g.wpi==1)tick(&g);
        int motion=patcar_motion(g.unit_state,binding);float end=patcar_turn_end(action);
        CharPose expected[8],actual[8],wrapped[8];CharSampleCursor cursor;
        chars_sample_prepare(&bank,ch,ch->motion0+motion,end,&cursor);
        for(unsigned bone=0;bone<8;bone++)chars_sample_prepared(&cursor,bone,expected+bone);
        for(int i=0;i<120;i++) {
            tick(&g);if(g.m[0].frame<end)continue;
            chars_sample_prepare(&bank,ch,ch->motion0+motion,displayed(&g),&cursor);
            for(unsigned bone=0;bone<8;bone++)chars_sample_prepared(&cursor,bone,actual+bone);
            assert(!memcmp(expected,actual,sizeof expected));checked++;
        }
        unsigned n=bank.motions[ch->motion0+motion].nframes;assert(end<n);
        chars_sample_prepare(&bank,ch,ch->motion0+motion,(float)n,&cursor);
        for(unsigned bone=0;bone<8;bone++)chars_sample_prepared(&cursor,bone,wrapped+bone);
        assert(memcmp(expected,wrapped,sizeof expected));
    }
}
/* The Kogane mission set on the prepared level, through the same two probes
   as enemycombat.c's patcar_terrain. */
static unsigned long probes;
static int wall_type(unsigned s){return s==1 || s==4 || s==18 || s==29;}
static int floor_accept(const ColTri *t,const float *n,const void *context){return !wall_type(t->surf);}
static void level_terrain(void *context,const float *a,const float *b,RivalTerrain *out)
{
    Collision *c=context;memset(out,0,sizeof *out);ColHit hit;probes++;
    if(!col_probe_gang_floor(c,a,b,3,&hit))return;
    out->hit=1;out->wall=wall_type(hit.surf);memcpy(out->point,hit.p,12);memcpy(out->normal,hit.n,12);
    if(!out->wall){out->floor=1;out->height=hit.p[1];}
    else {probes++;if(col_probe_filtered(c,a,b,3,floor_accept,NULL,&hit)){out->floor=1;out->height=hit.p[1];}}
}
static unsigned word(const unsigned char *p){unsigned v;memcpy(&v,p,4);return v;}
typedef struct NpcVehicleCollision NpcVehicleCollision;
#include "npc_vehicle_collision.h"
static void kogane(const char *level_path,const char *groups_path,const char *parked_path)
{
    static Collision level;assert(!col_load(&level,level_path));
    long size;unsigned char *data=readfile(groups_path,&size);assert(!memcmp(data,"GRP1",4));
    reset();combat.context=&level;combat.patcar_terrain=level_terrain;probes=0;
    unsigned records=word(data+4),seen=0;const unsigned char *q=data+8;
    unsigned long moving=0;
    /* 0929bc: the set's parked formation car is a solid of the level once
       its record is spawned, placed as npc.c's parked_police_matrix places
       it. Its walls are type 1 under mask 2, which a passing car's mask-3
       sweep sees. */
    NpcVehicleCollision *solids=NULL;float walls[4]={1e9f,1e9f,-1e9f,-1e9f},nearest=1e9f;
    if(parked_path) {
        solids=npc_vehicle_collision_load(&level,1);assert(solids);int bound=0;
        for(unsigned record=0;record<records;record++) {
            unsigned subs=word(q);q+=4;
            for(unsigned sub=0;sub<subs;sub++) {
                unsigned type=word(q),entries=word(q+40);const unsigned char *e=q+44;
                if(type==26 || type==27)for(unsigned k=1;k<entries;k++)if(word(e+28*k+24)) {
                    float pos[3],rotation[3],matrix[16];memcpy(pos,e+28*k,12);memcpy(rotation,e+28*k+12,12);
                    int32_t angles[3];for(int i=0;i<3;i++)angles[i]=(int32_t)lrintf(rotation[i]*(65536.f/6.283185307179586f));
                    angles[1]+=32768;source_trs(pos,angles,(float[3]){1,1,1},matrix);
                    assert(word(e+28*k+24)==1 && !bound++ && !npc_vehicle_collision_bind(solids,0,0,NPC_SOLID_CAR,parked_path));
                    assert(npc_vehicle_collision_active(solids,0,1,matrix));
                    for(int t=0;t<solids->cars[0].solid->triangles;t++)if(solids->cars[0].triangles[t].surf==1)for(int v=0;v<3;v++) {
                        const float *p=solids->cars[0].triangles[t].v+v*3;
                        walls[0]=fminf(walls[0],p[0]);walls[1]=fminf(walls[1],p[2]);walls[2]=fmaxf(walls[2],p[0]);walls[3]=fmaxf(walls[3],p[2]);
                    }
                }
                q=e+28*entries;
            }
        }
        assert(bound==1);q=data+8;
    }
    for(unsigned record=0;record<records;record++) {
        unsigned subs=word(q);q+=4;Gang cars[4];int count=0,trigger=0;float edge[8];
        for(unsigned sub=0;sub<subs;sub++) {
            unsigned type=word(q),entries=word(q+40);const unsigned char *e=q+44;
            if(type==11) {
                float route[GANG_MAX_WAYPOINTS][3],speeds[GANG_MAX_WAYPOINTS];int actions[GANG_MAX_WAYPOINTS];
                assert(count<4 && entries<=GANG_MAX_WAYPOINTS);
                for(unsigned k=0;k<entries;k++){memcpy(route[k],e+28*k,12);memcpy(speeds+k,e+28*k+12,4);memcpy(actions+k,e+28*k+24,4);}
                trigger=(int)word(q+4);memcpy(edge,q+8,32);
                gang_spawn_mover(cars+count,11,route,speeds,actions,(int)entries,trigger,edge);
                cars[count].combat=&combat;cars[count++].parent_flags=&parent;
            }
            q=e+28*entries;
        }
        if(!count)continue;
        seen+=count;
        if(trigger==3) {
            /* The real edge: walking west across it starts nothing, east does. */
            float middle=(edge[1]+edge[3])*.5f;
            player[0]=edge[0]+12.f;player[1]=cars[0].wp[0][1];player[2]=middle;
            for(int i=0;i<count;i++){tick(cars+i);tick(cars+i);}
            player[0]=edge[0]-12.f;for(int i=0;i<count;i++){tick(cars+i);assert(cars[i].state==1);}
            player[0]=edge[0]+12.f;for(int i=0;i<count;i++){tick(cars+i);assert(cars[i].state==2);}
            player[0]=player[2]=1e6f;
        }
        int left[4]={0},bumped_on_road[4]={0},parked[4]={0},airborne[4]={0};
        for(int t=0;t<30*40;t++) {
            for(int i=0;i<count;i++) {
                Gang *g=cars+i;if(!g->active)continue;
                if(t==3)g->flags|=0x1000;
                unsigned long before=probes;tick(g);if(probes!=before)moving++;
                if(!g->active){left[i]=t;continue;}
                if(solids) {
                    float dx=fmaxf(fmaxf(walls[0]-g->pos[0],g->pos[0]-walls[2]),0.f),dz=fmaxf(fmaxf(walls[1]-g->pos[2],g->pos[2]-walls[3]),0.f);
                    nearest=fminf(nearest,sqrtf(dx*dx+dz*dz));
                }
                if(g->flags&0x80)airborne[i]++;
                if((g->flags&0x200) && !airborne[i])bumped_on_road[i]=1;
                if((g->flags&0x80000) && g->speed==0.f)parked[i]=1;
            }
            gang_patcar_contacts(cars,count);
        }
        for(int i=0;i<count;i++) {
            const Gang *g=cars+i;
            if(g->wp_action[0]==14)assert(g->active && (g->flags&0x101)==0x101 && !left[i]); /* record 19 */
            else if(record==1)assert(g->active && parked[i]);                              /* spawned by no script */
            else assert(!g->active && left[i]>200 && left[i]<600 && !bumped_on_road[i] && !parked[i]);
            checked++;
        }
    }
    assert(seen==6 && probes<=moving+moving/20);
    /* No live car is stopped by the parked one: record 0's passes its
       north-east corner at 2.6 units, and every outcome above is the same
       with and without it. */
    if(solids){assert(nearest>2.f && nearest<3.5f);printf("Kogane set with the parked car solid: nearest pass %.2f units, ",nearest);}
    printf("Kogane set: %u cars, %lu level probes over %lu moving car ticks\n",seen,probes,moving);
    npc_vehicle_collision_free(solids);free(data);col_free(&level);
}
int main(int argc,char **argv)
{
    JgcHeader header={.n_chars=1};JgcChar model={.nmotions=16};JgcMotion motions[16];
    for(int i=0;i<16;i++){binding[i]=i;motions[i]=(JgcMotion){40,0};}
    bank=(Chars){.h=&header,.chars=&model,.motions=motions};all();
    if(argc==6) {
        unsigned char *data=readfile(argv[1],NULL),*maps=readfile(argv[2],NULL);
        bank=(Chars){.base=data,.h=(JgcHeader *)data};
        bank.chars=(JgcChar *)(data+bank.h->off_chars);bank.bones=(JgcBone *)(data+bank.h->off_bones);
        bank.motions=(JgcMotion *)(data+bank.h->off_motions);
        car_model=26;assert(!strcmp(bank.chars[car_model].name,"PatCar"));memcpy(binding,maps+176,16);
        all();real_poses();kogane(argv[3],argv[4],NULL);kogane(argv[3],argv[4],argv[5]);free(maps);free(data);
    }
    printf("PatCar checks passed: %u controller / pose samples\n",checked);return 0;
}
