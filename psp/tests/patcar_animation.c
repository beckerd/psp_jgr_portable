/* The route vehicles (group types 11 PatCar, 12 Bike, 14 Benz): the
   production route, action, unit and body code of patcar_drive.inc with the
   production trigger predicates and render selector. The level is a host
   plane unless prepared assets are given. */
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
#include "model_texture_mips.h"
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
static int kind=11; /* the vehicle the next spawn makes */
static int car_model,bike_model,benz_model;
static signed char binding[16],benz_binding[15];
static unsigned checked;
static int idle(int k){return k==12 ? 10:13;}
static int model_of(int k){return k==12 ? bike_model:k==14 ? benz_model:car_model;}
static int motion_of(int k,int state)
{return k==12 ? bike_motion(state):k==14 ? benz_motion(state,benz_binding):patcar_motion(state,binding);}

/* A floor plane, optionally ending at +x with an optional lower floor
   beyond, and an optional wall across x. */
typedef struct {float floor;int walled,edged,stepped;float wall,edge,lower;unsigned calls;float longest;} World;
static World world;
static GangCombat combat;
static unsigned parent;
static float player[3]={1e6f,0.f,1e6f};
static int impact_calls,impact_result,impact_attribute;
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
static int impact(void *context,const float corners[8][3],const float centre[3],const float previous[3],int attribute)
{
    impact_calls++;memcpy(impact_corners,corners,sizeof impact_corners);memcpy(impact_centre,centre,12);
    impact_attribute=attribute;
    return impact_result;
}
static void reset(void)
{
    memset(&world,0,sizeof world);world.floor=160.f;memset(&combat,0,sizeof combat);
    combat.context=&world;combat.patcar_terrain=plane;combat.patcar_impact=impact;
    parent=0;player[0]=player[2]=1e6f;player[1]=0.f;impact_calls=impact_result=0;
}
static unsigned clip_of(int k,int state)
{return bank.motions[bank.chars[model_of(k)].motion0+motion_of(k,state)].nframes;}
static unsigned clip(int state){return clip_of(11,state);}
static void clips(void)
{
    static const int kinds[3]={11,12,14};
    for(int i=0;i<3;i++) {
        unsigned short frames[17]={0};
        for(int state=0;state<(kinds[i]==12 ? 17:16);state++)frames[state]=(unsigned short)clip_of(kinds[i],state);
        gang_patcar_clips(kinds[i],frames);
    }
}
/* gang_tick: a retired group goes inactive before its child runs. */
static void tick(Gang *g)
{
    if(!g->active)return;
    if(g->flags&0x20){g->active=0;return;}
    mover_tick(g,player);memcpy(g->pprev,player,12);g->have_prev=1;
}
static Gang spawn(const float (*route)[3],const float *speeds,const int *actions,int count)
{
    static const float nowhere[8]={9e5f,9e5f,9e5f,9.1e5f,9.1e5f,9e5f,9.1e5f,9.1e5f};
    Gang g;gang_spawn_mover(&g,kind,route,speeds,actions,count,0,nowhere);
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
    tick(g);tick(g);assert(g->unit_state==idle(g->kind) && !gang_mover_hidden(g));
}
static float displayed(const Gang *g)
{
    int motion=motion_of(g->kind,g->unit_state);
    return gang_render_frame(g,g->m,motion,&bank,model_of(g->kind));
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
/* 080c10 / 081454, the Benz's twins and the Bike's 083e50 / 084664: a turn
   action latches its clip range and holds the root; action 11 hands the root
   back over the return clip. The cars turn in states 14 and 15 and return
   through 11 and 12; the Bike turns in 11 and 12 and returns through 8 and 9. */
static void turn_clips(void)
{
    static const float ends[2][8]={{10,10,13,13,16,16,21,21},{7,7,10,10,13,13,19,19}};
    static const int offsets[8]={0x2000,-0x2000,0x3000,-0x3000,0x4000,-0x4000,0x6000,-0x6000};
    int bike=kind==12;
    for(int action=1;action<=8;action++) {
        float route[5][3]={{0,160,0},{0,160,200},{action&1 ? 300.f:-300.f,160,200},{action&1 ? 300.f:-300.f,160,500},{0,160,500}};
        static const float speeds[5]={2,2,2,2,2};int actions[5]={0,action,11,0,0};
        reset();Gang g=spawn(route,speeds,actions,5);start(&g);
        while(g.wpi==1)tick(&g);
        int state=bike ? (action&1 ? 11:12):(action&1 ? 14:15),held=visual_of(&g);
        assert(g.unit_state==state && g.m[0].patcar.turn_action==action && (g.flags&0x800000));
        assert(g.m[0].patcar.turn_offset==offsets[action-1] && g.m[0].frame==0.f);
        int ticks=0;
        while(g.wpi==2) {
            tick(&g);ticks++;if(g.wpi!=2)break;
            /* A later entry or a skipped draw changes neither the range nor the root. */
            assert(g.unit_state==state && visual_of(&g)==held && !gang_render_resets_motion(&g));
            assert(g.m[0].frame==fminf((float)ticks,ends[bike][action-1]));
            float frame=g.m[0].frame;int motion=g.m[0].motion;
            assert(displayed(&g)==frame && displayed(&g)==frame && g.m[0].frame==frame && g.m[0].motion==motion);
            assert(fabsf(g.m[0].yaw-(float)held*9.58737992e-5f)<1e-6f);checked++;
        }
        assert(ticks>40 && abs((int16_t)(yaw_of(&g)-held))>0x3000);
        int back=bike ? (action&1 ? 8:9):(action&1 ? 11:12);
        /* 0adf84: the Benz alone keeps its turning bit through action 11. */
        assert(g.unit_state==back && ((g.flags&0x800000)!=0)==(kind==14) && visual_of(&g)==(int16_t)(held+offsets[action-1]));
        for(unsigned i=0;i<clip_of(kind,back)+2;i++)tick(&g);
        assert(g.unit_state==idle(kind) && visual_of(&g)==yaw_of(&g));
    }
    /* A second turn action does not restart a running turn. */
    static const float route[3][3]={{0,160,0},{0,160,200},{0,160,900}};
    static const float speeds[3]={2,2,2};static const int actions[3]={0,5,0};
    reset();Gang g=spawn(route,speeds,actions,3);start(&g);
    while(g.wpi==1)tick(&g);
    for(int i=0;i<12;i++)tick(&g);
    g.action=6;tick(&g);
    assert(g.unit_state==(bike ? 11:14) && g.m[0].patcar.turn_action==5 && g.m[0].frame==13.f);
}
/* 080cd0 / 080ee0 / 081110 and the Bike's 083f60 / 084144 / 08424c: the
   route ends. The vehicle coasts through its clip, brakes, parks, tells its
   parent and stops costing anything. A Benz at rest is then a solid. */
static void route_ends(void)
{
    static const int ending[2][4]={{9,10,13,15},{9,10,13,16}};
    int bike=kind==12;
    for(int k=0;k<4;k++) {
        int action=ending[bike][k],park=k==3;
        static const float route[3][3]={{0,160,0},{0,160,200},{300,160,200}};
        static const float speeds[3]={2,2,2};int actions[3]={0,action,0};
        reset();Gang g=spawn(route,speeds,actions,3);start(&g);
        while(g.wpi==1){tick(&g);assert(!gang_route_solid(&g));}
        int heading=yaw_of(&g),visual=visual_of(&g),ticks=0;float travelled=0.f;
        assert(g.flags&0x10000);
        if(action<=10)assert(g.unit_state==(bike ? (action==9 ? 11:12):(action==9 ? 14:15)) && (g.flags&0x800000));
        /* 084144 gives the stopping Bike its speed; the cars keep theirs. */
        if(action==13)assert(g.unit_state==(bike ? 3:2) && g.speed==(bike ? 3.f:2.f));
        while(!((g.flags&0x80000) && g.speed==0.f) && ticks<400) {
            float speed=g.speed;travelled+=step(&g);ticks++;
            assert(g.state==3 && g.wpi==2 && g.speed<=speed && abs((int16_t)(yaw_of(&g)-heading))<3);
            assert(!gang_route_solid(&g) || ((g.flags&0x80000) && g.speed==0.f));
        }
        assert(ticks<400 && travelled>10.f && travelled<80.f && !(parent&2));
        tick(&g);assert(parent&2); /* the route task reports the unit's parked bit a frame later */
        if(action==9)assert(g.unit_state==(bike ? 7:8) && visual_of(&g)==(int16_t)(visual+0x6000));
        if(action==10)assert(g.unit_state==(bike ? 6:7) && visual_of(&g)==(int16_t)(visual-0x6000));
        if(action==13)assert(g.unit_state==(bike ? 3:2) && g.m[0].frame==(float)(clip_of(kind,bike ? 3:2)-1));
        /* Parked: no probe, no body, no movement, the clip holds. */
        unsigned calls=world.calls;float pos[3],frame=g.m[0].frame;memcpy(pos,g.pos,12);
        player[0]=g.pos[0];player[1]=g.pos[1];player[2]=g.pos[2];
        for(int i=0;i<60;i++)tick(&g);
        assert(world.calls==calls && !memcmp(pos,g.pos,12) && !impact_calls && !g.m[0].patcar.body);
        /* The parking action leaves the driving state, whose loop keeps running. */
        if(park)assert(g.unit_state==idle(kind) && displayed(&g)==g.m[0].frame);
        else assert(g.m[0].frame==frame && displayed(&g)==frame);
        /* 0ad9c8: only the Benz leaves a solid, and only while it is there. */
        assert(gang_route_solid(&g)==(kind==14));
        g.flags|=0x20;assert(!gang_route_solid(&g));
        checked++;
    }
    if(bike)return;
    /* Record 19 of the Kogane set: action 14 on entry zero latches the stop
       before the trigger is ever asked. The car never appears. */
    static const float route[2][3]={{0,160,0},{0,160,200}};
    static const float speeds[2]={2,2};static const int actions[2]={14,13};
    reset();Gang g=spawn(route,speeds,actions,2);
    for(int i=0;i<300;i++){g.flags|=0x1000;tick(&g);}
    assert(g.active && (g.flags&0x101)==0x101 && gang_mover_hidden(&g) && g.state==3 && !world.calls && !(parent&1));
    assert(g.pos[0]==0.f && g.pos[2]==0.f && !g.m[0].patcar.body && !gang_route_solid(&g));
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
static void settle_as(Gang *cars,int action)
{
    for(int t=0;t<400;t++) {
        for(int i=0;i<2;i++)tick(cars+i);
        gang_patcar_contacts(cars,2);
    }
    for(int i=0;i<2;i++)assert((cars[i].flags&0x80000) && cars[i].speed==0.f && cars[i].action==action && cars[i].state==3);
}
static void settle(Gang *cars){settle_as(cars,14);}
static void box(const Gang *g,float low[3],float high[3])
{
    for(int j=0;j<3;j++){low[j]=1e9f;high[j]=-1e9f;}
    for(int i=0;i<8;i++)for(int j=0;j<3;j++) {
        low[j]=fminf(low[j],impact_corners[i][j]-g->pos[j]);high[j]=fmaxf(high[j],impact_corners[i][j]-g->pos[j]);
    }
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
    tick(&g);assert(impact_calls==1 && impact_attribute==30);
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
/* The Benz (0aad60 and its tables) is the PatCar's machine. What differs:
   its crash routine 0ae3d8 keeps no record of the partner it answered, and
   its pre-hook 0ac5c0 stands the contact normal up again on a frame in the
   air, so that the next sweep after a wall looks for the floor. */
static void benz(void)
{
    static const float speeds[2]={2,2};static const int actions[2]={0,0};
    static const float north[2][3]={{0,160,0},{0,160,900}};
    kind=14;reset();Gang g=spawn(north,speeds,actions,2);start(&g);
    for(int i=0;i<10;i++)tick(&g);
    assert(!impact_calls && g.m[0].patcar.body);
    player[0]=g.pos[0]+5.f;player[1]=g.pos[1];player[2]=g.pos[2]-11.f;
    tick(&g);assert(impact_calls==1 && impact_attribute==30);
    float low[3],high[3];box(&g,low,high);
    assert(fabsf(low[0]+9.9f)<.01f && fabsf(high[0]-9.9f)<.01f && fabsf(low[1]+.0578f)<.01f && fabsf(high[1]-12.8864f)<.01f);
    assert(fabsf(low[2]+36.799f)<.01f && fabsf(high[2]-8.4135f)<.01f);

    static const float east[2][3]={{0,160,0},{900,160,0}},west[2][3]={{400,160,0},{-500,160,0}};
    reset();Gang cars[2];cars[0]=spawn(east,speeds,actions,2);cars[1]=spawn(west,speeds,actions,2);
    start(cars);start(cars+1);crash_pair(cars,200);
    for(int i=0;i<2;i++)tick(cars+i);
    gang_patcar_contacts(cars,2);
    for(int i=0;i<2;i++) {
        assert(cars[i].action==14 && cars[i].unit_state==2 && cars[i].m[0].patcar.crash_state==2);
        /* The PatCar would now pass its partner over (bodies() above). */
        assert(cars[i].m[0].patcar.last_contact==-1 && cars[i].m[0].patcar.contact==cars[1-i].m[0].patcar.serial);
    }
    settle(cars);
    for(int i=0;i<2;i++)assert(gang_route_solid(cars+i) && cars[i].m[0].patcar.last_contact==-1);
    checked++;

    /* A wall where the floor ends: only the wall is in the list, the car is
       moved to its planned point and is in the air. */
    static const float run[2][3]={{0,160,0},{600,160,0}};static const float three[2]={3,3};
    for(int pass=0;pass<2;pass++) {
        kind=pass ? 14:11;reset();world.walled=1;world.wall=200.f;world.edged=1;world.edge=200.f;
        g=spawn(run,three,actions,2);start(&g);
        int seen=0;
        for(int t=0;t<400 && g.active && !seen;t++){tick(&g);seen=(g.flags&0x280)==0x280;}
        const float *n=g.m[0].patcar.normal;
        assert(seen && n[2]==0.f && n[0]==(kind==14 ? 0.f:-1.f) && n[1]==(kind==14 ? 1.f:0.f));
        checked++;
    }
    /* A wall on open floor: the Benz stops, comes to rest on the floor and
       is a solid from then on. */
    kind=14;reset();world.walled=1;world.wall=200.f;
    g=spawn(run,three,actions,2);start(&g);
    int ticks=0,bumped=0;
    while(!gang_route_solid(&g) && ticks<600){tick(&g);ticks++;if(g.flags&0x200)bumped=1;}
    assert(ticks<600 && bumped && g.unit_state==2 && g.action==13 && g.pos[1]==160.f && fabsf(g.pos[0]-200.f)<60.f);
    unsigned calls=world.calls;for(int i=0;i<60;i++)tick(&g);
    assert(world.calls==calls && gang_route_solid(&g));
    kind=11;checked++;
}
/* The Bike: actions 083e50 with the pass of 083ea8 behind them, states
   084664, crash 0844b8, body 083c94. */
static void bike(void)
{
    static const float speeds[5]={2,2,2,2,2};static const int none[5]={0,0,0,0,0};
    static const float north[2][3]={{0,160,0},{0,160,2000}};
    kind=12;
    /* 084a08: the ride loop. */
    reset();Gang g=spawn(north,speeds,none,2);start(&g);
    unsigned ride=clip_of(12,10);float frame=g.m[0].frame;
    for(unsigned i=0;i<3*ride;i++) {
        tick(&g);float next=frame+1.f>=(float)ride ? 0.f:frame+1.f;
        assert(g.unit_state==10 && g.m[0].frame==next && displayed(&g)==next && visual_of(&g)==yaw_of(&g));
        frame=next;checked++;
    }
    /* The body: 8.0 by 23.2 by 9.6, its node 5.98 behind and 3.12 above the origin; attribute 31. */
    assert(!impact_calls && g.m[0].patcar.body);
    player[0]=g.pos[0]+2.f;player[1]=g.pos[1];player[2]=g.pos[2];
    tick(&g);assert(impact_calls==1 && impact_attribute==31);
    float low[3],high[3];box(&g,low,high);
    assert(fabsf(low[0]+4.004f)<.01f && fabsf(high[0]-4.004f)<.01f && fabsf(low[1]+.0395f)<.01f && fabsf(high[1]-9.5986f)<.01f);
    assert(fabsf(low[2]+10.292f)<.01f && fabsf(high[2]-12.9528f)<.01f);
    assert(impact_centre[0]==g.pos[0] && fabsf(impact_centre[1]-g.pos[1]-3.1231f)<.01f && fabsf(impact_centre[2]-g.pos[2]+5.981f)<.01f);
    player[0]=g.pos[0]+45.f;tick(&g);assert(impact_calls==1); /* out of reach: no test at all */

    /* 084214 / 084234: action 14 lifts the front wheel and holds it up in a
       loop, action 15 sets it down. The ride loop's clock waits meanwhile. */
    static const float lane[5][3]={{0,160,0},{0,160,100},{0,160,300},{0,160,500},{0,160,2000}};
    static const int wheel[5]={0,14,15,0,0};
    reset();g=spawn(lane,speeds,wheel,5);start(&g);
    while(g.wpi==1)tick(&g);
    float clock=g.m[0].patcar.loop;unsigned up=clip_of(12,14),held=clip_of(12,15),down=clip_of(12,16);
    assert(g.unit_state==14 && g.m[0].frame==0.f);
    for(unsigned i=1;i<up;i++){tick(&g);assert(g.unit_state==14 && g.m[0].frame==(float)i && displayed(&g)==(float)i);}
    tick(&g);assert(g.unit_state==15);
    frame=-1.f;int loops=0;
    for(;;) {
        tick(&g);if(g.wpi!=2)break;
        float next=frame<0.f || frame+1.f>=(float)held ? 0.f:frame+1.f;
        assert(g.unit_state==15 && g.m[0].frame==next && displayed(&g)==next && g.m[0].patcar.loop==clock);
        if(frame>0.f && next==0.f)loops++;
        frame=next;checked++;
    }
    assert(loops>=1 && g.unit_state==16 && g.m[0].frame==0.f);
    for(unsigned i=1;i<down;i++){tick(&g);assert(g.unit_state==16 && g.m[0].frame==(float)i);}
    tick(&g);assert(g.unit_state==10 && g.state==2 && g.speed==2.f);
    tick(&g);assert(g.unit_state==10 && g.m[0].frame==clock && g.m[0].patcar.loop==clock);

    /* 083ea8: more than three frames in the air change the unit, the landing
       plays its clip, and the route goes on throughout. */
    static const float run[2][3]={{0,160,0},{600,160,0}};static const float three[2]={3,3};
    reset();world.edged=1;world.edge=200.f;world.stepped=1;world.lower=120.f;
    g=spawn(run,three,none,2);start(&g);
    int ticks=0,air=0,landed=0;
    while(!(landed && g.unit_state==10) && ticks<400) {
        tick(&g);ticks++;
        if(g.flags&0x80){air++;assert(!landed && g.unit_state==(air>3 ? 13:10));}
        else if(air && !landed){landed=ticks;assert(g.unit_state==16 && fabsf(g.pos[1]-120.f)<.01f && g.pos[0]>200.f);}
        else assert(g.unit_state==(landed ? 16:10) || (landed && g.unit_state==10));
        assert(g.state==2 && g.speed==3.f);checked++;
    }
    assert(ticks<400 && air>8 && landed && ticks-landed==(int)down);

    /* 0844b8 with a Bike for a partner: each falls to the side the push
       lies on, seen along its own movement, and remembers the partner. */
    for(int mirror=0;mirror<2;mirror++) {
        float x=mirror ? -5.f:5.f;
        float ahead[2][3]={{0,160,60},{0,160,2000}},behind[2][3]={{x,160,0},{x,160,2000}};
        static const float slow[2]={1,1},fast[2]={4,4};
        reset();Gang pair[2];pair[0]=spawn(ahead,slow,none,2);pair[1]=spawn(behind,fast,none,2);
        start(pair);start(pair+1);crash_pair(pair,200);
        assert(pair[1].pos[2]<pair[0].pos[2] && pair[0].pos[2]-pair[1].pos[2]<23.3f);
        for(int i=0;i<2;i++)tick(pair+i);
        gang_patcar_contacts(pair,2);
        for(int i=0;i<2;i++) {
            int side=(i==0)!=(mirror!=0) ? 4:5;
            assert(pair[i].action==18 && pair[i].unit_state==side && pair[i].m[0].patcar.crash_state==side && (pair[i].flags&0x110000)==0x110000);
            assert(pair[i].m[0].patcar.last_contact==pair[1-i].m[0].patcar.serial && !pair[i].m[0].patcar.contact);
        }
        /* 0.7 * (own move + away * mean speed): the slow one is thrown forward. */
        assert(pair[0].speed>pair[1].speed && pair[0].speed>1.f);
        settle_as(pair,18);
        for(int i=0;i<2;i++)assert(!gang_route_solid(pair+i) && pair[i].m[0].frame==(float)(clip_of(12,pair[i].unit_state)-1));
        checked++;
    }
    /* A Bike and a car never answer each other: no mission has both on the road. */
    reset();Gang mixed[2];mixed[0]=spawn(north,speeds,none,2);kind=14;mixed[1]=spawn(north,speeds,none,2);
    start(mixed);start(mixed+1);
    for(int t=0;t<30;t++) {
        for(int i=0;i<2;i++)tick(mixed+i);
        gang_patcar_contacts(mixed,2);
        for(int i=0;i<2;i++)assert(mixed[i].m[0].patcar.body && !mixed[i].m[0].patcar.contact && !mixed[i].m[0].patcar.touched);
    }
    kind=11;checked++;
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
    /* The Bike: its ride and wheel-up loops run free, a turn holds its
       range end, every other clip its last frame. */
    for(int state=2;state<=16;state++) {
        Gang g={.mode=3,.kind=12,.unit_state=state};g.m[0].frame=10000.f;g.m[0].patcar.turn_action=5;
        float shown=displayed(&g);
        assert(shown==(state==10 || state==15 ? 10000.f:state==11 || state==12 ? 13.f:(float)(clip_of(12,state)-1)));
    }
    for(int mode=0;mode<=10;mode++)for(int type=0;type<=32;type++) {
        Gang g={.mode=mode,.kind=type};
        int legacy=!gang_source_member(&g) && mode!=1 && mode!=2 && mode!=7 && mode!=8 && mode!=4 && mode!=9 && mode!=6 && mode!=5;
        assert(gang_render_resets_motion(&g)==(legacy && mode!=3));
    }
}
static void all(void)
{
    static const int kinds[3]={11,12,14};
    clips();
    for(int i=0;i<3;i++){kind=kinds[i];route_following();turn_clips();route_ends();}
    kind=11;level_contact();jump();bodies();benz();bike();edge_trigger();selector();
}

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
        int motion=patcar_motion(g.unit_state,binding);float end=patcar_turn_end(11,action);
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
static unsigned terrain_surface; /* what the last probe met first */
static float terrain_longest;
static int wall_type(unsigned s){return s==1 || s==4 || s==18 || s==29;}
static int floor_accept(const ColTri *t,const float *n,const void *context){return !wall_type(t->surf);}
static void level_terrain(void *context,const float *a,const float *b,RivalTerrain *out)
{
    Collision *c=context;memset(out,0,sizeof *out);ColHit hit;probes++;terrain_surface=0;
    float length=sqrtf((b[0]-a[0])*(b[0]-a[0])+(b[1]-a[1])*(b[1]-a[1])+(b[2]-a[2])*(b[2]-a[2]));
    if(length>terrain_longest)terrain_longest=length;
    if(!col_probe_gang_floor(c,a,b,3,&hit))return;
    terrain_surface=hit.surf;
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
/* One mission record's route vehicles on the prepared level, started as the
   mission starts them: all at once by the script's event, or each by its own
   trigger area. A Benz that has come to rest becomes a solid through the
   same call as in the game. */
typedef struct {
    int vehicles,parked,resting,solids,flagged,walls,quiet;
    unsigned long probes,moving;
} MissionRun;
static void solid_place(void *context,int i,float matrix[16])
{Gang **parked=context;gang_member_matrix(parked[i],parked[i]->m,matrix);}
static MissionRun mission(const char *level_path,const char *groups_path,const char *benz_path,unsigned want,unsigned type,int forced)
{
    static Collision level;assert(!col_load(&level,level_path));
    long size;unsigned char *data=readfile(groups_path,&size);assert(!memcmp(data,"GRP1",4));
    reset();combat.context=&level;combat.patcar_terrain=level_terrain;probes=0;terrain_longest=0.f;
    unsigned records=word(data+4);const unsigned char *q=data+8;
    Gang cars[16];int count=0;assert(want<records);
    for(unsigned record=0;record<=want;record++) {
        unsigned subs=word(q);q+=4;
        for(unsigned sub=0;sub<subs;sub++) {
            unsigned entries=word(q+40);const unsigned char *e=q+44;
            if(record==want && word(q)==type) {
                float route[GANG_MAX_WAYPOINTS][3],speeds[GANG_MAX_WAYPOINTS],area[8];int actions[GANG_MAX_WAYPOINTS];
                assert(count<16 && entries && entries<=GANG_MAX_WAYPOINTS);
                for(unsigned k=0;k<entries;k++){memcpy(route[k],e+28*k,12);memcpy(speeds+k,e+28*k+12,4);memcpy(actions+k,e+28*k+24,4);}
                memcpy(area,q+8,32);
                gang_spawn_mover(cars+count,(int)type,route,speeds,actions,(int)entries,(int)word(q+4),area);
                cars[count].combat=&combat;cars[count++].parent_flags=&parent;
            }
            q=e+28*entries;
        }
    }
    NpcVehicleCollision *solids=NULL;
    if(type==14){solids=npc_vehicle_collision_route_load(&level,16,benz_path);assert(solids && !npc_vehicle_collision_route(solids,NULL,0,solid_place,NULL));}
    MissionRun r={.vehicles=count};unsigned stood[16]={0};
    for(int t=0;t<900;t++) {
        int probed=0;
        for(int i=0;i<count;i++) {
            Gang *g=cars+i;
            if(t==3) {
                if(forced)g->flags|=0x1000;
                else {
                    assert(g->trig==0); /* a trigger area: stand in it */
                    player[0]=(g->quad[0]+g->quad[2]+g->quad[4])/3.f;player[1]=g->pos[1];player[2]=(g->quad[1]+g->quad[3]+g->quad[5])/3.f;
                }
            }
            unsigned long before=probes;tick(g);
            if(t==3){assert(g->state==2);player[0]=player[2]=1e6f;}
            if(probes!=before){r.moving++;probed=1;if(terrain_surface)stood[i]=terrain_surface;}
            if(g->flags&0x200)r.walls++;
            assert(g->active && !(g->flags&0x20));
        }
        r.quiet=probed ? 0:r.quiet+1;
        gang_patcar_contacts(cars,count);
        if(solids) {
            unsigned short ids[16];Gang *parked[16];int n=0;
            for(int i=0;i<count;i++)if(gang_route_solid(cars+i)){ids[n]=(unsigned short)gang_route_serial(cars+i);parked[n++]=cars+i;}
            int live=npc_vehicle_collision_route(solids,ids,n,solid_place,parked);
            assert(live==n && live>=r.solids && !solids->error);r.solids=live;
        }
        if((parent&2) && !r.flagged)r.flagged=t;
        /* A script that deletes the group on this report does so now. */
        if(type==12 && r.flagged)break;
    }
    for(int i=0;i<count;i++) {
        const Gang *g=cars+i;
        if(g->flags&0x80000)r.parked++;
        if(!((g->flags&0x80000) && g->speed==0.f && g->vy==0.f && !(g->flags&0x80)))continue;
        /* No vehicle comes to rest on a parked one, its own included. */
        r.resting++;assert(stood[i] && stood[i]!=56 && !wall_type(stood[i]));
    }
    r.probes=probes;
    assert(r.probes<=r.moving+r.moving/20 && terrain_longest<20.f);
    if(solids) {
        /* The solid is where the car is drawn: a probe down onto the car
           meets its roof, and no longer once the car has gone. */
        Gang *g=cars;float above[3]={g->pos[0],g->pos[1]+30.f,g->pos[2]},below[3]={g->pos[0],g->pos[1]-5.f,g->pos[2]};
        const PatCarState *c=&g->m[0].patcar;
        above[0]=below[0]=c->centre[0];above[2]=below[2]=c->centre[2]; /* the middle of the body box */
        ColHit hit;assert(col_probe_gang_floor(&level,above,below,3,&hit) && hit.surf==56);
        /* The solid's own frame is the model's: 19.8 wide, from 41.5 behind
           the origin to 14.3 ahead of it, its roof 14.2 up. */
        assert(hit.p[1]>g->pos[1]+8.f && hit.p[1]<g->pos[1]+14.3f);
        g->flags|=0x20;tick(g);assert(!g->active);
        unsigned short ids[16];Gang *parked[16];int n=0;
        for(int i=0;i<count;i++)if(gang_route_solid(cars+i)){ids[n]=(unsigned short)gang_route_serial(cars+i);parked[n++]=cars+i;}
        assert(n==r.solids-1 && npc_vehicle_collision_route(solids,ids,n,solid_place,parked)==n);
        /* The road itself, a little above or below the origin on a hill. */
        assert(col_probe_gang_floor(&level,above,below,3,&hit) && hit.surf!=56 && fabsf(hit.p[1]-g->pos[1])<4.f);
        assert(!npc_vehicle_collision_route(solids,NULL,0,solid_place,NULL) && !solids->routed);
        assert(col_probe_gang_floor(&level,above,below,3,&hit) && hit.surf!=56);
    }
    npc_vehicle_collision_free(solids);free(data);col_free(&level);
    checked+=(unsigned)count;
    return r;
}
static void missions(char **path)
{
    /* path: Shibuya level, its mission sets 2 and 4, Benten level, its set 23, the Benz solid. */
    /* Shibuya, set 2: nine Bikes in three groups, each started by the script
       when a tag is sprayed. Every route ends in the stop of action 13, and
       the script deletes a group when its first Bike reports parked. */
    static const int bikes[3]={3,2,4};unsigned long probed=0,moved=0;int first=1000,last=0;
    for(unsigned record=2;record<=4;record++) {
        MissionRun r=mission(path[0],path[1],NULL,record,12,1);
        assert(r.vehicles==bikes[record-2] && r.flagged>250 && r.flagged<600 && r.parked>=1 && !r.walls && r.probes==r.moving);
        probed+=r.probes;moved+=r.moving;if(r.flagged<first)first=r.flagged;if(r.flagged>last)last=r.flagged;
    }
    printf("Shibuya set 2: 9 Bikes in 3 groups, a group's first Bike parks after %d to %d frames, %lu level probes over %lu moving Bike ticks\n",first,last,probed,moved);
    /* Shibuya, set 4: five Benz started together. Their routes meet; they
       crash, stop and stay as solids. */
    MissionRun r=mission(path[0],path[2],path[5],25,14,1);
    assert(r.vehicles==5 && r.parked==5 && r.resting==5 && r.solids==5 && r.quiet>300 && !r.walls);
    printf("Shibuya set 4: 5 Benz parked as solids, %lu level probes over %lu moving car ticks, none for the last %d frames\n",r.probes,r.moving,r.quiet);
    /* Benten, set 23: eight Benz, each started from its own trigger area.
       Six of the eight routes run into a wall of the level. */
    r=mission(path[3],path[4],path[5],58,14,0);
    assert(r.vehicles==8 && r.parked==8 && r.resting==8 && r.solids==8 && r.quiet>300 && r.walls);
    printf("Benten set 23: 8 Benz parked as solids, %lu level probes over %lu moving car ticks, none for the last %d frames\n",r.probes,r.moving,r.quiet);
}
/* 0acc7c gives a Benz on a route the two roots of the parked Benz (1b63ec,
   1b63f0) and one picture (list 1b63fc). The roster's Benz and its distant
   model are those trees, node for node and batch for batch the parked
   bank's two models, and the picture their textured batches name is
   prepared with its own lower levels. */
static void benz_roots(const char *path)
{
    unsigned char *data=readfile(path,NULL);const unsigned char *own=bank.base;
    const JgcHeader *h=(const JgcHeader *)data,*o=bank.h;
    const JgcChar *parked=(const JgcChar *)(data+h->off_chars),*driven=bank.chars+benz_model;
    assert(!memcmp(h->magic,"JGC2",4) && !memcmp(o->magic,"JGC2",4));
    assert(h->n_chars>=4 && !strcmp(parked[2].name,"ParkedBenz") && !strcmp(parked[3].name,"ParkedBenzFar"));
    /* the bank's own directory names the distant model, as the game reads it */
    unsigned directory[2],benz_far_model;
    assert(!memcmp(own+68,"JCL1",4));memcpy(directory,own+72,sizeof directory);
    assert((unsigned)benz_model<directory[0]);memcpy(&benz_far_model,own+directory[1]+4u*(unsigned)benz_model,4);
    assert(driven->nbones==7 && driven->nmotions==15 && benz_far_model<o->n_chars && !strcmp(bank.chars[benz_far_model].name,"BenzLow"));
    unsigned batches=0,vertices=0,levels=0;
    for(int k=0;k<2;k++) {
        const JgcChar *a=bank.chars+(k ? benz_far_model:(unsigned)benz_model),*b=parked+2+k;
        /* the distant model is posed with the detailed model's clips */
        assert(a->nbones==driven->nbones && a->motion0==driven->motion0 && a->nmotions==driven->nmotions && b->nbones==a->nbones);
        for(unsigned n=0;n<a->nbones;n++) {
            const JgcBone *p=(const JgcBone *)(own+o->off_bones)+a->bone0+n,*q=(const JgcBone *)(data+h->off_bones)+b->bone0+n;
            /* a parent is an index into its own bank */
            int up=p->parent<0 ? -1:p->parent-(int)a->bone0,other=q->parent<0 ? -1:q->parent-(int)b->bone0;
            assert(up==other && p->ev==q->ev && !memcmp(p->pos,q->pos,12) && !memcmp(p->ang,q->ang,12) && !memcmp(p->scl,q->scl,12));
            assert(p->nbatch==q->nbatch);
            for(unsigned i=0;i<p->nbatch;i++) {
                const JgcBatch *x=(const JgcBatch *)(own+o->off_batches)+p->batch0+i,*y=(const JgcBatch *)(data+h->off_batches)+q->batch0+i;
                assert(x->flags==y->flags && x->n_vert==y->n_vert && x->n_idx==y->n_idx);
                assert(!memcmp(own+o->off_verts+28u*x->vert_off,data+h->off_verts+28u*y->vert_off,28u*x->n_vert));
                assert(!memcmp(own+o->off_idx+2u*x->idx_off,data+h->off_idx+2u*y->idx_off,2u*x->n_idx));
                batches++;vertices+=x->n_vert;
                if(x->flags&4)continue; /* a batch without a picture */
                assert(x->tex<o->n_tex);
                const JgcTex *t=(const JgcTex *)(own+o->off_tex)+x->tex;
                assert(t->w==128 && t->h==128 && (t->mip_layout&MODEL_MIP_INDEXED));
                assert(model_mip_chain_bytes(t->w,t->h,t->mip_layout) && model_mip_palette_valid(t->mip_layout,t->off_clut,t->off_pix));
                levels=t->mip_layout&15u;
            }
            checked++;
        }
    }
    assert(levels==7);
    printf("Benz: the roster's two models are the parked Benz's %u nodes and %u batches (%u vertices); their picture keeps %u lower levels\n",
           driven->nbones,batches,vertices,levels);
    free(data);
}
/* A picture prepared with the levels the disc stores for it: one palette of
   16-bit colours, then every level down to a single texel. */
static unsigned picture_levels(const JgcTex *t)
{
    assert(t->w==t->h && (t->mip_layout&MODEL_MIP_INDEXED) && (t->mip_layout&15u)==model_mip_levels(t->w));
    assert(model_mip_chain_bytes(t->w,t->h,t->mip_layout) && model_mip_palette_valid(t->mip_layout,t->off_clut,t->off_pix));
    return t->mip_layout&15u;
}
/* 07fd8c draws the patrol car with the car's and the beacon's picture (list
   1b8d20), 083314 the bike with its own and the same beacon (list 1b8f90),
   0acc7c the Benz with one. Each of those four pictures and each of the
   parked bank's four keeps its own lower levels, and a parked vehicle's
   picture is the cast's, byte for byte, wherever the cast draws it. */
static void vehicle_pictures(const char *path)
{
    unsigned char *data=readfile(path,NULL);const unsigned char *own=bank.base;
    const JgcHeader *h=(const JgcHeader *)data,*o=bank.h;
    const JgcTex *cast=(const JgcTex *)(own+o->off_tex),*parked=(const JgcTex *)(data+h->off_tex);
    unsigned directory[2],used[8],count=0,widths[3]={0,0,0},shared=0;
    assert(!memcmp(own+68,"JCL1",4));memcpy(directory,own+72,sizeof directory);
    const int detailed[3]={car_model,bike_model,benz_model};
    for(unsigned k=0;k<6;k++) {
        unsigned model=(unsigned)detailed[k/2];
        if(k&1){assert(model<directory[0]);memcpy(&model,own+directory[1]+4u*model,4);assert(model<o->n_chars);}
        const JgcChar *c=bank.chars+model;unsigned drawn=0;
        for(unsigned n=0;n<c->nbones;n++) {
            const JgcBone *bone=(const JgcBone *)(own+o->off_bones)+c->bone0+n;
            for(unsigned i=0;i<bone->nbatch;i++) {
                const JgcBatch *b=(const JgcBatch *)(own+o->off_batches)+bone->batch0+i;
                if(b->flags&4)continue; /* a batch without a picture */
                assert(b->tex<o->n_tex);picture_levels(cast+b->tex);drawn++;
                if(cast[b->tex].w>widths[k/2])widths[k/2]=cast[b->tex].w;
                unsigned at=0;while(at<count && used[at]!=b->tex)at++;
                if(at==count){assert(count<8);used[count++]=b->tex;}
            }
        }
        assert(drawn);
    }
    /* car and beacon, bike and that beacon, Benz: four pictures */
    assert(count==4 && widths[0]==128 && widths[1]==256 && widths[2]==128);
    assert(h->n_tex==4 && !memcmp(h->magic,"JGC2",4));
    for(unsigned i=0;i<h->n_tex;i++) {
        const JgcTex *a=parked+i;unsigned bytes=a->off_pix-a->off_clut+model_mip_chain_bytes(a->w,a->h,a->mip_layout);
        picture_levels(a);
        for(unsigned k=0;k<count;k++) {
            const JgcTex *b=cast+used[k];
            if(a->w==b->w && a->flags==b->flags && a->mip_layout==b->mip_layout && a->off_pix-a->off_clut==b->off_pix-b->off_clut &&
               !memcmp(data+a->off_clut,own+b->off_clut,bytes)){shared++;break;}
        }
    }
    /* the parked car, the beacon and the parked Benz; the van is the bank's own */
    assert(shared==3);
    printf("Vehicle pictures: %u of the cast (patrol car %u, bike %u, Benz %u wide) and the parked bank's %u keep their own levels; %u parked pictures are the cast's bytes\n",
           count,widths[0],widths[1],widths[2],h->n_tex,shared);
    free(data);
}
int main(int argc,char **argv)
{
    JgcHeader header={.n_chars=1};JgcChar model={.nmotions=16};JgcMotion motions[16];
    for(int i=0;i<16;i++){binding[i]=i;motions[i]=(JgcMotion){40,0};}
    for(int i=0;i<15;i++)benz_binding[i]=i;
    bank=(Chars){.h=&header,.chars=&model,.motions=motions};all();
    if(argc==13) {
        /* chars, enemy maps, Kogane level, its set 10, the patrol car solid, missions()'s six, the parked vehicles' bank. */
        unsigned char *data=readfile(argv[1],NULL),*maps=readfile(argv[2],NULL);
        bank=(Chars){.base=data,.h=(JgcHeader *)data};
        bank.chars=(JgcChar *)(data+bank.h->off_chars);bank.bones=(JgcBone *)(data+bank.h->off_bones);
        bank.motions=(JgcMotion *)(data+bank.h->off_motions);
        car_model=26;bike_model=34;benz_model=36;
        assert(!strcmp(bank.chars[car_model].name,"PatCar") && !strcmp(bank.chars[bike_model].name,"Bike") && !strcmp(bank.chars[benz_model].name,"Benz"));
        memcpy(binding,maps+176,16);memcpy(benz_binding,maps+192,15);
        all();real_poses();kogane(argv[3],argv[4],NULL);kogane(argv[3],argv[4],argv[5]);missions(argv+6);benz_roots(argv[12]);vehicle_pictures(argv[12]);free(maps);free(data);
    } else assert(argc==1);
    printf("Route vehicle checks passed: %u controller / pose samples\n",checked);return 0;
}
