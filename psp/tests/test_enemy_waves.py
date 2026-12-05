"""Exercise the runtime's stationary formation banks and reinforcement lineups."""
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


def wave_file(slots):
    magic = b'WAV2' if slots == 5 else b'WAV1'
    rows = bytearray(struct.pack('<4sII', magic, 2, 1))
    for index in range(3):
        if index == 1:
            rows.extend(struct.pack('<I', 2))
        for slot in range(slots):
            x = 100 * index + slot
            rows.extend(struct.pack('<4f', x, x+10, x+20, x*.5))
        rows.extend(struct.pack('<I', 45+index))
    return rows


def standing_squads():
    """A group file with made-up numbers: a paratrooper post and a rooftop
    post with a parked car, each led by its anchor entry."""
    def sub(kind, trigger, entries):
        rows = struct.pack('<II8fI', kind, trigger, -4, 2, 4, 2, -4, 12, 4, 12, len(entries))
        for x, y, z, yaw, last in entries:
            rows += struct.pack('<3f3fI', x, y, z, 0, yaw, 0, last)
        return rows
    post = sub(28, 5, [(10, 5, 20, .5, 0), (11, 12.5, 21, 1, 0)])
    roof = sub(29, 0, [(30, 0, 40, 2, 0), (31, 61.25, 41, 2.5, 0), (32, 7.25, 42, 3, 1)])
    return struct.pack('<4sII', b'GRP1', 1, 2) + post + roof


def car_solid():
    """A bank of the parked patrol car solid's shape, 26 triangles over 16
    distinct corners, with made-up coordinates."""
    corners = [(float(i % 4), float(i // 4), float(i * i % 7)) for i in range(16)]
    rows = bytearray(struct.pack('<4sIII', b'COL1', 26, 0, 0))
    for i in range(26):
        for j in (i % 16, (i + 1) % 16, (i + 5) % 16):
            rows.extend(struct.pack('<3f', *corners[j]))
        rows.extend(struct.pack('<4H', 1, 2, 0, 4))
    return rows


RUNTIME = r'''
#include <assert.h>
#define PSP_SEEK_CUR SEEK_CUR
/* npc.c uses only these player angle/animation adapters. Leave the PSP's
   unrelated 32-bit HUD pointer tables out of the native test build. */
#define PLAYER_H
float player_fsca_sin(int angle);
int player_anim(int motion);
#include "npc.c"

static JgcHeader banks[4];
static unsigned requests[4],rolls;
static const Chars *texture_source[3];
int chars_load(Chars *bank,const char *path)
{
    const char *files[]={"foot_officer.jgc","foot_riot.jgc","foot_agent.jgc","policevehicles.jgc"};
    for(int i=0;i<4;i++)if(!strcmp(path,files[i])){requests[i]++;bank->h=banks+i;return 0;}
    return -1;
}
int chars_load_sharing(Chars *bank,const char *path,const Chars *owner,unsigned slot)
{
    assert(slot==0);
    int result=chars_load(bank,path);
    assert(result==0 && bank->h-banks>=0 && bank->h-banks<3);
    texture_source[bank->h-banks]=owner;
    return result;
}
int col_surface_remove(Collision *world,int handle){(void)world;(void)handle;assert(0);return -1;}

static unsigned random15(void *context)
{
    (void)context;
    rolls++;
    return (rolls%4)*8192;
}
static void stationary(void)
{
    const int types[]={26,26,27,28,29,26,26};
    JgcHeader header={.n_chars=31};JgcChar models[31]={0};
    Chars roster={.h=&header,.chars=models};
    models[16].nbones=models[30].nbones=20; /* Riot officer missing from this cast. */
    Ped p[7]={0};
    Npcs n={.count=7,.p=p};
    for(int i=0;i<7;i++){p[i].type=types[i];p[i].list=1000;p[i].ch=rival_model(p[i].type,0);}
    p[5].pose=1;p[6].list=2000;
    const int roles[]={0,0,1,-1,2,-1,-1};
    for(int i=0;i<7;i++)assert(foot_bank(p+i)==roles[i]);
    /* The parked car (actor 5) needs the level's collision and its
       prepared solid, policecar.col in the working folder; without the
       level the bank is refused before anything is loaded. Nothing is
       published while the car is not active and seen. */
    Collision world={0};
    assert(npcs_load_vehicle_models(&n,NULL,&roster)==-4 && !n.vehicle_collision);
    for(int i=0;i<4;i++)assert(!requests[i]);
    assert(!npcs_load_vehicle_models(&n,&world,&roster));
    assert(!npcs_load_vehicle_models(&n,&world,&roster));
    assert(n.vehicle_collision && n.vehicle_collision->count==1 && n.vehicle_collision->cars[0].actor==5);
    assert(n.vehicle_collision->cars[0].solid==n.vehicle_collision->solids[NPC_SOLID_CAR] &&
           n.vehicle_collision->cars[0].solid->triangles==26 && n.vehicle_collision->cars[0].solid->vertices==16);
    assert(!n.vehicle_collision->solids[NPC_SOLID_BENZ] && !n.vehicle_collision->solids[NPC_SOLID_BUS]);
    assert(!n.vehicle_collision->cars[0].handle && !n.vehicle_collision->cars[0].triangles && !world.surfaces);
    assert(texture_source[0]==&roster && !texture_source[1] && texture_source[2]==&roster);
    for(int i=0;i<4;i++)assert(requests[i]==1);
    for(int i=0;i<3;i++)assert(n.foot_models[i].h==banks+i);
    assert(n.police_vehicles.h==banks+3);
    npc_vehicle_collision_free(n.vehicle_collision);
}
static void lineup(const Npcs *s,int slot_count,int start,int count,int model,int motion,int duration)
{
    assert(s->count==6 && s->wave_first==1 && s->p[0].type==99);
    for(int i=0;i<5;i++){
        const Ped *p=s->p+s->wave_first+i;
        assert(p->active==(i<count && i<slot_count));
        if(p->active){
            int x=start+i;
            assert(p->x==x && p->y==x+10 && p->z==x+20 && p->yaw==x*.5f);
            assert(p->ch==model && p->anim==motion && p->atk_timer==duration);
            assert(p->frame>=0 && p->frame<40 && p->near && p->view_mode==1);
        }
    }
}
static void waves(const char *path,int slots)
{
    JgcHeader h={.n_chars=31};
    JgcChar model[31]={0};JgcMotion motions[40]={0};
    Chars cast={.h=&h,.chars=model,.motions=motions};
    model[16].nbones=model[30].nbones=20;
    model[16].nmotions=model[30].nmotions=40;
    motions[39].nframes=20;motions[5].nframes=40;
    GangCombat combat={.random15=random15};
    Npcs s={.combat=&combat,.count=1,.p=calloc(1,sizeof(Ped))};
    s.p[0].type=99;rolls=0;
    assert(!npcs_load_waves(&s,path,NULL) && s.wave_count==3);
    npcs_wave(&s,2001,1,3,29,3,&cast); /* Missing from this mission's cast. */
    npcs_wave(&s,2001,5,3,30,3,&cast); /* Missing segment. */
    npcs_wave(&s,2001,0,0,16,0,&cast);
    lineup(&s,slots,0,0,-1,-1,0);
    assert(rolls==0);
    npcs_wave(&s,2001,1,3,30,3,&cast);
    lineup(&s,slots,200,3,30,5,47);
    assert(rolls==5 && s.p[1].frame==10.f && s.p[3].frame==30.f);
    npcs_wave(&s,2000,0,0,16,5,&cast);
    lineup(&s,slots,0,5,16,39,45);
    npcs_wave(&s,2001,0,0,16,3,&cast);
    lineup(&s,slots,100,3,16,39,46); /* Old fourth and fifth members retired. */
    assert(rolls==15);
    free(s.p);free(s.wave_lineups);
}
/* Standing squads. Clip lengths, places and the orders block are made up;
   the members' own numbers are the ones each kind is made with. */
static unsigned shot_log[16],shot_count,probe_count,gas_log[8],gas_count,voice_log[8],voice_count,gun_cues;
static int blocked_now;
static unsigned test_shot(void *context,const float *from,const float *target,int kind,int mode)
{
    (void)context;(void)from;(void)target;(void)kind;
    if(mode==2){probe_count++;return 77;}
    assert(shot_count<16);shot_log[shot_count++]=(unsigned)mode;return 0;
}
static int test_shot_result(void *context,unsigned probe){(void)context;assert(probe==77);return blocked_now;}
static void test_gas(void *context,const float *from,int kind)
{(void)context;(void)from;assert(gas_count<8);gas_log[gas_count++]=(unsigned)kind;}
static void test_voice(void *context,int event,const float *at)
{(void)context;(void)at;assert(voice_count<8);voice_log[voice_count++]=(unsigned)event;}
static unsigned test_gun_sound(void *context,unsigned owner,int reference,const float *at)
{(void)context;(void)owner;(void)reference;(void)at;gun_cues++;return 5;}
static void squad_orders(void)
{
    /* Ten updates between volleys, two between members, two orders a volley. */
    const SquadOrdersPar par={10,2,2};
    TankOrders o={0};unsigned flags=0,m[3]={0x40,0,0x40};
    assert(!squad_orders_tick(&o,&par,&flags,m,3,0,0,1) && o.state==1 && o.clock==1);
    for(int i=0;i<10;i++)assert(!squad_orders_tick(&o,&par,&flags,m,3,0,0,1));
    assert(o.state==1 && o.clock==11); /* the clock runs on; nothing without the leader's word */
    flags|=2;
    assert(!squad_orders_tick(&o,&par,&flags,m,3,0,0,1) && o.state==2);
    assert(squad_orders_tick(&o,&par,&flags,m,3,0,0,1)==1 && o.state==3 && (flags&8) && o.left==2); /* the command */
    assert(squad_orders_tick(&o,&par,&flags,m,3,0,0,1)==2 && (flags&0x80000000u) && o.clock==1 && m[0]==0x40);
    assert(!squad_orders_tick(&o,&par,&flags,m,3,0,0,1) && m[0]==0x80000042u && o.cursor==1 && o.left==1);
    squad_orders_tick(&o,&par,&flags,m,3,0,0,1);
    squad_orders_tick(&o,&par,&flags,m,3,0,0,1);
    assert(m[1]==0 && o.cursor==2 && o.left==1); /* never out of view yet: passed over, the order kept */
    squad_orders_tick(&o,&par,&flags,m,3,0,0,1);
    squad_orders_tick(&o,&par,&flags,m,3,0,0,1);
    assert(m[2]==0x80000042u && o.cursor==3 && o.left==0 && (flags&0x80000000u));
    squad_orders_tick(&o,&par,&flags,m,3,0,0,1);
    assert(!(flags&0x80000000u) && o.cursor==0 && o.clock==7 && o.state==3);
    for(int i=0;i<3;i++)assert(!squad_orders_tick(&o,&par,&flags,m,3,0,0,1));
    assert(squad_orders_tick(&o,&par,&flags,m,3,0,0,1)==2 && o.clock==1); /* the next volley, an interval on */
    /* Between volleys the player has to stay within reach and no arrest be on. */
    TankOrders far={.state=3,.clock=3};flags=2;
    assert(!squad_orders_tick(&far,&par,&flags,m,3,0,0,0) && !(flags&2) && far.state==3);
    squad_orders_tick(&far,&par,&flags,m,3,0,0,1);assert(far.state==0);
    TankOrders arrest={.state=3,.clock=3,.left=2};flags=0x80000002u;
    squad_orders_tick(&arrest,&par,&flags,m,3,0,1,1);assert(flags==2 && arrest.cursor==0);
    squad_orders_tick(&arrest,&par,&flags,m,3,0,1,1);assert(!flags);
    TankOrders held={.state=3,.clock=3};flags=0x4002;
    squad_orders_tick(&held,&par,&flags,m,3,0,0,1);assert(flags==0x4000);
    TankOrders leaving={.state=3,.clock=3};flags=0x12;
    squad_orders_tick(&leaving,&par,&flags,m,3,0,0,1);assert(flags==0x10 && leaving.state==0);
    /* A member still at it: the squad stands down and asks again half an interval on. */
    TankOrders busy={.state=1,.clock=10};unsigned one[1]={0x42};flags=2;
    squad_orders_tick(&busy,&par,&flags,one,1,0,0,1);assert(!flags && busy.state==1 && busy.clock==6);
    TankOrders other={.state=1,.clock=10};one[0]=0x40;flags=2;
    squad_orders_tick(&other,&par,&flags,one,1,1,0,1);assert(!flags && other.state==1 && other.clock==11);
    /* No wait between members: the first is told on the update the volley starts. */
    const SquadOrdersPar quick={10,0,5};
    TankOrders q={.state=3,.clock=10};unsigned pair[2]={0x40,0x40};flags=2;
    assert(squad_orders_tick(&q,&quick,&flags,pair,2,0,0,1)==2 && pair[0]==0x80000042u && pair[1]==0x40);
    squad_orders_tick(&q,&quick,&flags,pair,2,0,0,1);assert(pair[1]==0x80000042u && (flags&0x80000000u));
    squad_orders_tick(&q,&quick,&flags,pair,2,0,0,1);assert(!(flags&0x80000000u) && q.cursor==0);
    /* The tanks' routine is the same one with their block. */
    const SquadOrdersPar tank={90,9,5};
    TankOrders a={0},b={0};unsigned fa=0,fb=0,ma[2]={0x40,0x40},mb[2]={0x40,0x40};
    for(int i=0;i<400;i++) {
        if(i==50){fa|=2;fb|=2;}
        if(i==200){ma[0]&=~2u;mb[0]&=~2u;ma[1]&=~2u;mb[1]&=~2u;}
        tank_orders_tick(&a,&fa,ma,2,0,0,i<300);
        squad_orders_tick(&b,&tank,&fb,mb,2,0,0,i<300);
        assert(!memcmp(&a,&b,sizeof a) && fa==fb && !memcmp(ma,mb,sizeof ma));
    }
    assert(ma[0]&0x80000000u);
}
/* One member from the order to the end of its volley. `when` receives the
   update, counted from the order, of each shot or shell. */
static void squad_member(int type,int blocked,int *when,int *lowered,int *idle,int *standing,float *facing)
{
    static const SquadAnim clips={{0,1,2,3},{12,7,9,5}};
    GangCombat combat={.shot=test_shot,.shot_result=test_shot_result,.gas=test_gas,
        .gun_sound=test_gun_sound,.random15=random15,.vulnerable=1};
    Npcs s={.combat=&combat};
    NpcSquad q={.face=0.f};
    Ped p={.type=type,.active=1};
    shot_count=probe_count=gas_count=gun_cues=0;blocked_now=blocked;rolls=2; /* the next roll picks the third shell */
    for(int i=0;i<5;i++) {
        shooter_tick(&s,&p,&q,&clips,50.f,0.f);
        assert(p.armed==1 && p.anim==0 && p.frame==(float)i && p.yaw==0.f); /* waits without turning */
    }
    p.combat_flags|=0x80000002u;
    *lowered=*idle=*standing=-1;
    int seen_probe=-1,ready=-1;
    for(int k=0;k<260 && *standing<0;k++) {
        unsigned shots=shot_count+gas_count;
        combat.warning=0;
        if(type==29 && k==135)p.combat_flags|=2; /* an order while the gun comes down is lost */
        shooter_tick(&s,&p,&q,&clips,50.f,0.f);
        if(k==0)assert(p.armed==3 && p.anim==1 && p.frame==0.f && p.yaw==0.f); /* the gun comes up at once */
        if(k==1)assert(p.armed==4 && p.frame==1.f && fabsf(p.yaw-.5235988f)<1e-4f);
        if(k==3)assert(fabsf(p.yaw-1.5707963f)<1e-4f);
        if(ready<0 && (p.combat_flags&0x40000u))ready=k;
        if(seen_probe<0 && probe_count)seen_probe=k;
        if(seen_probe>=0 && k>seen_probe && p.armed==4 && !shot_count)assert(combat.warning==!blocked);
        if(shot_count+gas_count>shots)*when++=k;
        if(*lowered<0 && p.anim==3)*lowered=k;
        if(*lowered>=0 && *idle<0 && p.anim==0)*idle=k;
        if(*idle>=0 && p.armed==2)*standing=k;
        if(type==29 && k==136)assert(p.armed==5 && !(p.combat_flags&2));
    }
    assert(ready==(type==28 ? 0:7));
    /* The aim is tried once, 45 updates before the first shot (the police: 54). */
    assert(type==27 ? seen_probe<0 && !probe_count:seen_probe==(type==26 ? 52:61) && probe_count==1);
    assert(!(p.combat_flags&0xe0040002u));
    /* Between volleys the member looks where the squad's anchor looks. */
    for(int i=0;i<3;i++)shooter_tick(&s,&p,&q,&clips,50.f,0.f);
    *facing=p.yaw;
}
static void squad_members(void)
{
    int when[8],lowered,idle,standing;float facing;
    /* Assassin: 105 updates with the gun up, then five shots six apart; the
       first misses on purpose, the rest are aimed while the way is clear.
       The firing clip (9) starts again with every shot. */
    squad_member(29,0,when,&lowered,&idle,&standing,&facing);
    assert(shot_count==5 && when[0]==106 && when[1]==112 && when[4]==130);
    assert(shot_log[0]==0 && shot_log[1]==1 && shot_log[4]==1);
    assert(lowered==139 && idle==145 && standing==146 && fabsf(facing)<1e-4f);
    assert(gun_cues==25); /* the report is kept up from the first shot to the last */
    squad_member(29,1,when,&lowered,&idle,&standing,&facing);
    assert(shot_count==5 && shot_log[1]==0 && shot_log[4]==0); /* something in the way: unaimed */
    /* Paratrooper: no clip that raises the gun, shots three apart. */
    squad_member(28,0,when,&lowered,&idle,&standing,&facing);
    assert(shot_count==5 && when[0]==106 && when[4]==118 && lowered==127 && idle==133 && standing==134);
    /* Police officer: two shots, 120 apart. */
    squad_member(26,0,when,&lowered,&idle,&standing,&facing);
    assert(shot_count==2 && when[0]==106 && when[1]==226 && lowered==235);
    /* Riot officer: three shells 90 apart from the moment the launcher is
       up, the kinds in turn; the last one leaves the firing clip alone. */
    squad_member(27,0,when,&lowered,&idle,&standing,&facing);
    assert(!shot_count && gas_count==3 && when[0]==8 && when[1]==98 && when[2]==188);
    assert(gas_log[0]==2 && gas_log[1]==0 && gas_log[2]==1 && !gun_cues);
    assert(lowered==188 && idle==194 && standing==195);
}
static void squad_area(void)
{
    /* A local area four wide from 2 to 12 ahead of an anchor at (10,20). */
    NpcSquad q={.trigger=5,.pos={10,0,20},.yaw=0.f,.quad={-4,2, 4,2, -4,12, 4,12}};
    q.face=q.yaw+3.14159265359f; /* as the anchor is made */
    assert(squad_trigger(&q,10.f,13.f) && !squad_trigger(&q,10.f,27.f));
    q.face=atan2f(7.f,0.f); /* turned to a player seven to the side */
    assert(squad_trigger(&q,17.f,20.f) && !squad_trigger(&q,10.f,13.f));
    q.face=atan2f(20.f,0.f); /* once it points at the player only the distance counts */
    assert(!squad_trigger(&q,30.f,20.f));
    q.leader.flags=0x1000; /* a forced start is taken once */
    assert(squad_trigger(&q,30.f,20.f) && !q.leader.flags && !squad_trigger(&q,30.f,20.f));
    /* The world area of the other kind does not move. */
    NpcSquad w={.trigger=0,.pos={10,0,20},.face=1.f,.quad={-4,2, 4,2, -4,12, 4,12}};
    assert(squad_trigger(&w,0.f,7.f) && !squad_trigger(&w,10.f,27.f));
}
/* The parked vehicle's matrix is built with the player's sine adapter. */
float player_fsca_sin(int angle){return sinf((angle&65535)*(6.28318530718f/65536.f));}
/* A floor well below every record, for a loader that would look for one. */
static int floor_calls;
int col_ground(const Collision *c,float x,float y,float z,float up,float down,ColHit *hit)
{
    (void)c;(void)x;(void)z;(void)up;(void)down;
    floor_calls++;hit->p[1]=y-36.f;
    return 1;
}
static void standing_height(const char *path)
{
    /* 092844, 0af758, 0af348 and 0aec38 make a standing member where his
       record says, half a circle round from its angle, and never look for
       the floor: he may stand well above the nearest one. The anchor looks
       half a circle round as well; a parked vehicle keeps its own rule. */
    Collision world={0};
    Npcs s={0};
    assert(!npcs_load_groups(&s,path,&world));
    assert(s.nsquads==2 && s.count==3 && !floor_calls);
    const float pi=3.14159265359f;
    const NpcSquad *post=s.squads,*roof=s.squads+1;
    assert(post->type==28 && post->trigger==5 && post->first==0 && post->count==1);
    assert(post->pos[0]==10 && post->pos[1]==5 && post->pos[2]==20 && post->yaw==.5f && post->face==.5f+pi);
    assert(roof->type==29 && roof->trigger==0 && roof->first==1 && roof->count==2 && roof->face==2.f+pi);
    const Ped *trooper=s.p,*agent=s.p+1,*car=s.p+2;
    assert(trooper->type==28 && trooper->squad==1 && trooper->x==11 && trooper->y==12.5f && trooper->z==21);
    assert(trooper->yaw==1.f+pi && trooper->spawn_yaw==trooper->yaw && trooper->wp[0][1]==12.5f);
    assert(agent->type==29 && agent->squad==2 && agent->y==61.25f && agent->yaw==2.5f+pi && agent->wp[0][1]==61.25f);
    assert(car->pose==1 && car->squad==2 && car->y==7.25f && car->wp[0][1]==7.25f && car->yaw==3.f);
    free(s.p);free(s.squads);
}
static void squad_whole(void)
{
    /* Two assassins and their anchor; the player stands in the area from
       the start, 30 from the anchor, then 130 from it. */
    GangCombat combat={.shot=test_shot,.shot_result=test_shot_result,.gun_sound=test_gun_sound,
        .sound=test_voice,.random15=random15,.vulnerable=1};
    Ped p[2]={{.type=29,.active=1,.seen=1,.x=5,.z=5},{.type=29,.active=1,.x=-5,.z=5}};
    NpcSquad q={.owner=1,.type=29,.trigger=0,.first=0,.count=2,.quad={-200,-200, 200,-200, -200,200, 200,200}};
    Npcs s={.combat=&combat,.p=p,.count=2,.squads=&q,.nsquads=1,.on_graph=1};
    q.face=3.14159265359f;voice_count=0;
    int told=-1,stood_down=-1;
    for(int t=1;t<=140 && stood_down<0;t++) {
        float px=t<=125 ? 0.f:130.f,pz=t<=125 ? 30.f:0.f;
        squads_tick(&s,px,pz);
        if(t==1)assert(q.leader.state==1 && (q.leader.flags&0x101)==0x101);
        if(t==2)assert(q.leader.state==2 && !q.leader.flags); /* a member has been out of view */
        if(t==3)assert(q.leader.state==3 && (q.leader.flags&2) && q.face==3.14159265359f);
        if(t==4)assert((q.leader.flags&0x20002)==0x20002 && fabsf(q.face)<1e-6f); /* the anchor looks at the player */
        if(told<0 && (p[0].combat_flags&2))told=t;
        if(told>0 && t==told+1)assert(!(p[1].combat_flags&2) && (q.leader.flags&0x80000000u)); /* never out of view: no order for the second */
        if(told>0 && t==told+2)assert(!(q.leader.flags&0x80000000u) && q.cursor==0); /* the volley is over */
        if(told>0 && t>told+1 && !(q.leader.flags&2))stood_down=t;
        if(told>0 && t==told)p[0].combat_flags&=~2u; /* this test has no member update */
    }
    /* The clock has run since the squad was made: 120, the command, the volley. */
    assert(told==123 && !voice_count);
    assert(stood_down==126); /* out of reach between volleys: the squad stands down */
    /* The riot police say Ready and Fire, and go on off the route graphs. */
    Ped r[1]={{.type=27,.active=1,.seen=1}};
    NpcSquad g={.owner=1,.type=27,.trigger=0,.first=0,.count=1,.quad={-200,-200, 200,-200, -200,200, 200,200}};
    Npcs n={.combat=&combat,.p=r,.count=1,.squads=&g,.nsquads=1,.on_graph=1};
    for(int t=1;t<=153;t++){squads_tick(&n,0.f,30.f);if(t>=10)n.on_graph=0;}
    assert(voice_count==2 && voice_log[0]==0x10006 && voice_log[1]==0x10007 && !(r[0].combat_flags&2));
    for(int t=154;t<=158;t++){assert(!(r[0].combat_flags&2));squads_tick(&n,0.f,30.f);}
    assert((r[0].combat_flags&2) && (g.leader.flags&2)); /* six updates from the word to the first officer */
    /* Any other kind stands down once the player is off the graphs. */
    g.type=29;r[0].type=29;r[0].combat_flags&=~2u;
    for(int t=0;t<12;t++)squads_tick(&n,0.f,30.f);
    assert(!(g.leader.flags&2) && g.leader.state==2);
}
int main(int argc,char **argv)
{
    assert(argc==5);
    standing_height(argv[4]);
    squad_orders();
    squad_members();
    squad_area();
    squad_whole();
    stationary();
    waves(argv[1],5);
    waves(argv[2],4);
    Npcs invalid={0};
    assert(npcs_load_waves(&invalid,argv[3],NULL)<0 && !invalid.p && !invalid.wave_lineups);
}
'''


class EnemyWaves(unittest.TestCase):
    def test_stationary_texture_matches_original_owner(self):
        assets=os.environ.get('JGR_TEST_ASSETS')
        if not assets:self.skipTest('Set JGR_TEST_ASSETS for the original-disc banks')
        shapes=Path(assets)
        if not (shapes/'foot_officer.jgc').exists():self.skipTest('Stationary formation banks unavailable')
        roster=(shapes/'chars_roster.bin').read_bytes()
        self.assertEqual(roster[:4],b'JCR2')
        def sheet(bank):
            count,table=struct.unpack_from('<I',bank,24)[0],struct.unpack_from('<I',bank,52)[0]
            self.assertGreaterEqual(count,1)
            w,h,flags,mips,palette,pixels=struct.unpack_from('<4H2I',bank,table)
            self.assertEqual((w,h,mips,pixels-palette),(256,256,0,1024))
            return flags,bank[palette:pixels+w*h]
        for family,model in [('officer',16),('riot',17),('agent',30)]:
            offset,length=struct.unpack_from('<2I',roster,32+model*16)
            self.assertEqual(sheet((shapes/f'foot_{family}.jgc').read_bytes()),
                             sheet(roster[offset:offset+length]),family)

    def test_runtime(self):
        with tempfile.TemporaryDirectory(prefix='jgr-waves-') as directory:
            work = Path(directory)
            code = work/'wave.c'
            code.write_text(RUNTIME)
            files = [work/name for name in ('new.wav','old.wav','bad.wav','posts.grp')]
            for path,data in zip(files, (wave_file(5),wave_file(4),wave_file(5)[:-1],standing_squads())):
                path.write_bytes(data)
            (work/'policecar.col').write_bytes(car_solid())
            exe = work/'test'
            subprocess.run([
                'cc','-std=gnu99','-O1','-g','-ffunction-sections','-fdata-sections',
                '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                '-DJGR_PORTABLE_ASSETS=1','-DJGR_DIAGNOSTICS=0',
                '-Ipsp/src','-Ipsp/tests/stubs','-Ipsp/tests/render_stubs',
                str(code), 'psp/src/source_data_mixed_npc_c__local_0.c',
                '-Wl,-dead_strip' if sys.platform=='darwin' else '-Wl,--gc-sections',
                '-lm','-o',exe,
            ], cwd=ROOT,check=True)
            subprocess.run([exe,*files],cwd=work,check=True)
