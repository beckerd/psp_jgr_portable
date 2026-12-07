/* Exercise the production group update. Synthetic formation parameters leave
   the skaters' pursuers at rest so their spacing is directly observable. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/gang.h"
#include "../src/enemy_tank.h"
#include "../src/tank_solid.h"

/* Clip lengths come from prepared data; a fixture writes its own. */
extern unsigned char PARA_FRAMES[30] __asm__("jgr_ptr_para_source_PARA_FRAMES");
/* The attack clock's table likewise; the numbers written here are the fixture's own. */
extern unsigned PARA_ATTACK[9] __asm__("jgr_ptr_para_source_PARA_ATTACK");
/* And the length of the machine-gun motion laid over a burst. */
extern unsigned PARA_FIRING_FRAMES __asm__("jgr_ptr_para_source_PARA_FIRING_FRAMES");

static Gang groups[4];
static GangCombat combat;
static Graphs graphs;
static float player[3];
static const float parameters[24] = {[9] = 3, [10] = 32, [12] = 16, [13] = 16};
/* The squad kinds of the case that runs, named when a place is wrong. */
static int case_kinds[2];

/* gang.c uses the PSP's player angle adapter when linked as a whole. */
float player_fsca_sin(int angle)
{
    return sinf((angle & 65535) * (6.28318530718f / 65536.f));
}

static void reset(void)
{
    memset(groups, 0, sizeof groups);
    memset(&combat, 0, sizeof combat);
    memset(player, 0, sizeof player);
}

static Gang *squad(int index, int kind, int members)
{
    Gang *g = &groups[index];
    const float origin[3] = {0};
    gang_spawn(g, kind, kind, origin, 0, members, NULL, 4, NULL);
    g->flags = 0;
    g->state = 2;
    g->log_state = 3;
    g->par = parameters;
    for (int i = 0; i < members; i++) {
        g->m[i].state = 3;
        g->m[i].flags = 0;
        g->m[i].anim = 0;
    }
    return g;
}

static void tick(int count)
{
    gang_crowd_begin(&combat, groups, count, player);
    for (int i = 0; i < count; i++) {
        Gang *g = &groups[i];
        g->combat = &combat;
        gang_player_graph(g, NULL);
        gang_tick(g, &graphs, 0, player, 0, 1, 0, NULL, NULL);
    }
}

static void position(const GangMember *m, float x, float y, float z)
{
    int match = fabsf(m->pos[0] - x) < .0001f &&
                fabsf(m->pos[1] - y) < .0001f &&
                fabsf(m->pos[2] - z) < .0001f;
    if (!match) {
        fprintf(stderr, "kinds %d and %d: expected (%g, %g, %g), got (%g, %g, %g)\n",
                case_kinds[0], case_kinds[1], x, y, z, m->pos[0], m->pos[1], m->pos[2]);
    }
    assert(match);
}

static void separated_pair(int kind_a, int kind_b)
{
    case_kinds[0] = kind_a;
    case_kinds[1] = kind_b;
    reset();
    Gang *a = squad(0, kind_a, 1);
    Gang *b = squad(1, kind_b, 1);
    b->m[0].pos[0] = 2;
    tick(2);
    position(&a->m[0], -1, 0, 0);
    position(&b->m[0], 2.5f, 0, 0);
}

static void single_squad(void)
{
    reset();
    Gang *a = squad(0, 0, 1);
    tick(1);
    position(&a->m[0], 0, 0, 0);

    reset();
    a = squad(0, 3, 2);
    a->m[1].pos[2] = 2;
    tick(1);
    position(&a->m[0], 0, 0, -1);
    position(&a->m[1], 0, 0, 2.5f);
}

static void reused_squad_slot(void)
{
    reset();
    Gang *a = squad(0, 0, 1);
    Gang *b = squad(1, 3, 1);
    b->m[0].pos[0] = 200;
    tick(2);
    position(&a->m[0], 0, 0, 0);
    position(&b->m[0], 200, 0, 0);

    /* A new mission encounter occupies the old slot on the next tick. */
    b = squad(1, 0, 1);
    b->m[0].pos[0] = 2;
    tick(2);
    position(&a->m[0], -1, 0, 0);
    position(&b->m[0], 2.5f, 0, 0);
}

static void approaching_squad(void)
{
    reset();
    Gang *a = squad(0, 0, 1);
    Gang *b = squad(1, 3, 1);
    /* The first officer starts six units away and runs three units toward
       the agent before the agent updates in the same simulation tick. */
    a->m[0].pos[2] = 6;
    a->m[0].yaw = 3.14159265359f;
    a->m[0].speed = a->speed = 3;
    tick(2);
    position(&a->m[0], 0, 0, 3);
    position(&b->m[0], 0, 0, -.5f);
}

static void own_squad_first(void)
{
    reset();
    Gang *a = squad(0, 0, 2);
    a->m[1].pos[0] = 2;
    Gang *b = squad(1, 3, 1);
    b->m[0].pos[0] = -1;
    tick(2);
    position(&a->m[0], -1, 0, 0);
    position(&a->m[1], 2.5f, 0, 0);
}

/* Every family whose members run the common update is spaced by the one
   rule: two bodies above one another are left alone, and a body is only
   there to be met within fifty units of the player. Kairiki comes alone,
   so his pair is two squads. */
static void family_spacing(int kind)
{
    case_kinds[0] = case_kinds[1] = kind;
    for (int pass = 0; pass < 2; pass++) {
        reset();
        Gang *g = squad(0, kind, 2);
        int squads = g->nmem < 2 ? 2 : 1;
        GangMember *first = &g->m[0];
        GangMember *second = squads == 2 ? &squad(1, kind, 1)->m[0] : &g->m[1];
        if (!pass) {
            second->pos[1] = 2;
            tick(squads);
            position(first, 0, 0, 0);
            position(second, 0, 2, 0);
            continue;
        }
        second->pos[0] = 2;
        player[2] = 50;
        tick(squads);
        position(first, 0, 0, 0);
        position(second, 2, 0, 0);
        player[2] = 49.9f;
        tick(squads);
        position(first, -1, 0, 0);
        position(second, 2.5f, 0, 0);
    }
}

static void no_separation(float x, float y, float z)
{
    reset();
    Gang *a = squad(0, 0, 1);
    Gang *b = squad(1, 3, 1);
    b->m[0].pos[0] = x;
    b->m[0].pos[1] = y;
    b->m[0].pos[2] = z;
    tick(2);
    position(&a->m[0], 0, 0, 0);
    position(&b->m[0], x, y, z);
}

static void exclusions(void)
{
    reset();
    Gang *officer = squad(0, 0, 1);
    Gang *inactive = squad(1, 3, 1);
    inactive->active = 0;
    inactive->m[0].pos[0] = 1;
    Gang *retired = squad(2, 3, 1);
    retired->m[0].flags |= 0x20;
    retired->m[0].pos[0] = 2;
    /* A Bomb trooper's update has no spacing step, and the port gives him
       no body for the others to meet. */
    Gang *bomber = squad(3, 5, 1);
    bomber->m[0].pos[0] = 3;
    tick(4);
    position(&officer->m[0], 0, 0, 0);
    position(&retired->m[0], 2, 0, 0);
    position(&bomber->m[0], 3, 0, 0);
}

static void registration(void)
{
    /* Exactly 50 units above the officer. The agent is closer to the
       player, but both actors must qualify, regardless of update order. */
    reset();
    Gang *officer = squad(0, 0, 1);
    Gang *agent = squad(1, 3, 1);
    player[1] = 50;
    agent->m[0].pos[0] = 1;
    agent->m[0].pos[1] = 1;
    tick(2);
    position(&officer->m[0], 0, 0, 0);
    position(&agent->m[0], 1, 1, 0);

    const int kinds[]={0,3,7};
    for(unsigned k=0;k<sizeof kinds/sizeof *kinds;k++) {
        /* The same registration boundary applies within a single squad,
           parachute troopers included. */
        reset();
        Gang *g=squad(0,kinds[k],2);
        player[0]=50;
        g->m[1].pos[0]=2;
        tick(1);
        position(&g->m[0],0,0,0);
        position(&g->m[1],2,0,0);
        player[0]=49.99f;
        tick(1);
        position(&g->m[0],-1,0,0);
        position(&g->m[1],2.5f,0,0);
    }

    const unsigned excluded[] = {0x100, 0x1000000, 0x2000000, 0x4000000};
    for (unsigned i = 0; i < sizeof excluded / sizeof *excluded; i++) {
        reset();
        officer = squad(0, 0, 1);
        agent = squad(1, 3, 1);
        agent->m[0].pos[0] = 2;
        agent->m[0].flags = excluded[i];
        tick(2);
        position(&officer->m[0], 0, 0, 0);
        position(&agent->m[0], 2, 0, 0);
    }
}

static int player_contact(void *context, const void *group, const void *member, SourceActorContact *contact)
{
    int *calls = context;
    assert(member == &groups[0].m[0]);
    (*calls)++;
    memset(contact, 0, sizeof *contact);
    return 1;
}

static void tackle(void)
{
    reset();
    Gang *officer = squad(0, 0, 1);
    Gang *agent = squad(1, 3, 1);
    officer->m[0].state = 5;
    agent->m[0].state = 7;
    agent->m[0].pos[0] = 2;
    PoliceGrips grips = {0};
    int calls = 0;
    combat.context = &calls;
    combat.police_contact = player_contact;
    combat.grips = &grips;
    combat.grip_eligible = 1;
    tick(2);
    assert(calls == 1);
    assert(officer->m[0].state == 16);
    assert(police_grip_count(&grips) == 1);
    assert(grips.owner[officer->m[0].police.slot] == officer->m[0].police.token);
    /* The officer attached during its turn and has left the contact list. */
    position(&agent->m[0], 2, 0, 0);
}

typedef struct {
    int has_floor,has_wall,wall_hits;
} TerrainFixture;

/* A level floor at Y=0 and a vertical wall at Z=4. Return intersections
   along the same submitted segment as the stage collision adapter. */
static void terrain(void *context,const float *from,const float *to,unsigned flags,RivalTerrain *result)
{
    TerrainFixture *scene=context;
    float top=from[1]+3.f,bottom=to[1]-((flags&2)?0.f:1.f);
    float floor_t=2.f;
    memset(result,0,sizeof *result);
    if(scene->has_floor && top>=0.f && bottom<=0.f) {
        floor_t=top/(top-bottom);
        result->hit=result->floor=1;
        result->point[0]=from[0]+floor_t*(to[0]-from[0]);
        result->point[2]=from[2]+floor_t*(to[2]-from[2]);
    }
    if(scene->has_wall && from[2]>4.f && to[2]<=4.f) {
        float wall_t=(4.f-from[2])/(to[2]-from[2]);
        if(wall_t<floor_t) {
            scene->wall_hits++;
            result->hit=result->wall=1;
            result->point[0]=from[0]+wall_t*(to[0]-from[0]);
            result->point[2]=4.f;
            result->normal[2]=1.f;
        }
    }
}

static Gang *running_agent(TerrainFixture *scene,float *par)
{
    reset();
    Gang *g=squad(0,3,1);
    memcpy(par,parameters,sizeof parameters);
    par[17]=.25f;
    par[18]=2.f;
    g->par=par;
    g->m[0].pos[2]=6.f;
    g->m[0].yaw=3.14159265359f;
    g->m[0].speed=g->speed=3.f;
    combat.police_terrain=terrain;
    combat.context=scene;
    return g;
}

static int spawn_floor(void *context,const float *from,const float *to,unsigned flags,float *height)
{
    (void)from;(void)to;(void)flags;
    ++*(int *)context;
    *height=0.f;
    return 1;
}

static void formation_spawn_height(void)
{
    const int kinds[]={0,3,5,23};
    for(int i=0;i<4;i++)for(int airborne=0;airborne<=1;airborne++) {
        reset();
        Gang *g=squad(0,kinds[i],1);
        GangMember *m=g->m;
        g->pos[1]=m->pos[1]=1.19f;
        m->off[0]=2.f;
        m->state=0;
        m->flags=airborne?0x80:0;
        int floor_calls=0;
        combat.context=&floor_calls;
        combat.police_floor=spawn_floor;
        tick(1);
        assert(floor_calls==airborne);
        assert(fabsf(m->pos[1]-(airborne?0.f:1.19f))<.0001f);
    }
}

static void terrain_strides(void)
{
    float par[24];
    TerrainFixture scene={.has_floor=1};
    Gang *g=running_agent(&scene,par);
    tick(1);
    position(&g->m[0],0,0,6); /* the first stride is still pending */
    tick(1);
    position(&g->m[0],0,0,3.75f);

    scene.has_wall=1;
    g=running_agent(&scene,par);
    tick(1);
    assert(scene.wall_hits==1);
    tick(1);
    position(&g->m[0],0,0,5); /* hit at 4, one unit back along its normal */
    tick(1);
    assert(fabsf(g->m[0].pos[0])>1.f && fabsf(g->m[0].pos[2]-5.f)<.001f);

    scene=(TerrainFixture){0}; /* the same stride runs off a ledge */
    g=running_agent(&scene,par);
    tick(1);
    assert(!g->m[0].police.grounded && g->m[0].police.vy==-.25f);
    tick(1);
    position(&g->m[0],0,0,3);
    tick(1);
    assert(g->m[0].pos[1]<0.f && (g->m[0].flags&0x80));
}

static int facing(const GangMember *m)
{
    return (int)lrintf(m->yaw*10430.378350470453f)&65535;
}

static Gang *turning_agent(TerrainFixture *scene,float *par,float speed)
{
    /* Six units in front of its place and facing a quarter turn away from it. */
    Gang *g=running_agent(scene,par);
    par[21]=par[22]=4096.f;
    g->m[0].yaw=1.57079632679f;
    g->m[0].speed=g->speed=speed;
    return g;
}

static void stride_facing(void)
{
    /* 0752ca and 0746f4: a walking member turns its heading at once and
       keeps its facing until the stride is finished. */
    float par[24];
    TerrainFixture scene={.has_floor=1};
    Gang *g=turning_agent(&scene,par,3.f);
    GangMember *m=g->m;
    tick(1);
    assert(facing(m)==0x4000 && m->aim==0x5000);
    position(m,0,0,6);
    tick(1);
    assert(abs(facing(m)-0x5000)<=2); /* the direction of the finished stride */
    assert(m->aim==((facing(m)+4096)&65535));
    assert(m->pos[0]>2.f && m->pos[2]<5.5f);

    /* 06da4c leaves the angles alone when the stride is shorter than 0.1 on
       both axes, so a slow member keeps turning from the same facing. */
    g=turning_agent(&scene,par,.1f);
    m=g->m;
    for(int i=0;i<4;i++){tick(1);assert(m->yaw==1.57079632679f && m->aim==0x5000);}
    assert(m->pos[0]>.15f);

    /* A standing member faces its heading at once. */
    g=turning_agent(&scene,par,0.f);
    m=g->m;
    tick(1);
    assert(facing(m)==0x5000);
    position(m,0,0,6);
}

static void trooper_lowering(void)
{
    /* 07d024 with 0bdf30: the weapon is lowered until the frame has passed
       the clip's last one; 07cd84 leaves the state on the tick after. */
    reset();
    memset(PARA_FRAMES,14,sizeof PARA_FRAMES);
    Gang *g=squad(0,7,1);
    GangMember *m=g->m;
    m->state=21;m->anim=24;
    for(int i=0;i<14;i++)tick(1);
    assert(m->state==21 && m->anim==24 && m->frame==13.f);
    tick(1);
    assert(m->state==21 && m->anim!=24);
    tick(1);
    assert(m->state==3);
    memset(PARA_FRAMES,0,sizeof PARA_FRAMES);
}

static void trooper_orders_pass_on(void)
{
    /* 074408: a firing squad's orders that its own members did not take go
       to the squad linked behind it once that squad stands in its place
       (074694). The squad behind has no order clock of its own (074448) and
       does not give way to the squad in front (0742b8); the squad in front
       waits for those orders (0744be) and then ends the attack for the
       whole chain (074544). The fixture's player is on no graph, which ends
       an attack as soon as nobody is giving orders. */
    for(int in_place=1;in_place>=0;in_place--) {
        reset();
        memset(PARA_FRAMES,14,sizeof PARA_FRAMES);
        PARA_ATTACK[0]=10;PARA_ATTACK[3]=1;PARA_ATTACK[5]=1;PARA_ATTACK[6]=2;PARA_ATTACK[7]=2;
        player[0]=1000.f;
        Gang *front=squad(0,7,1),*behind=squad(1,7,1);
        front->formation_next=behind;behind->formation_lead=front;
        front->flags=2;behind->flags=in_place?0x40:0;
        for(int i=0;i<12;i++)tick(2);
        assert((front->flags&0x8000000au)==0xa && behind->flags==(in_place?0x40u:0u));
        tick(2); /* the order to the squad's only member, one order left over */
        assert((front->flags&0x80000002u)==0x80000002u && (front->m[0].flags&2));
        if(!in_place) {
            assert(!behind->flags && !(behind->m[0].flags&2));
            for(int i=0;i<8;i++){tick(2);assert(!(behind->flags&2) && !(behind->m[0].flags&2));}
            assert(!(front->flags&2));
            continue;
        }
        assert((behind->flags&0x8000000au)==0x8000000au && behind->fire_left==1);
        tick(2);
        assert(!(front->flags&0x80000000u) && (front->flags&2) && !(behind->m[0].flags&2));
        tick(2); /* the squad behind orders its own member */
        assert((behind->flags&0x80000002u)==0x80000002u && (behind->m[0].flags&2) && (front->flags&2));
        tick(2);
        assert(!(behind->flags&0x80000000u) && (behind->flags&2) && (front->flags&2));
        tick(2); /* nobody is giving orders any more: the attack ends for both */
        assert(!(front->flags&2) && !(behind->flags&2));
    }
    memset(PARA_FRAMES,0,sizeof PARA_FRAMES);
    memset(PARA_ATTACK,0,sizeof PARA_ATTACK);
}

static void trooper_landing(void)
{
    /* 07c918 and 07c98c move through 074f30, so a descending trooper is
       swept like a walking one: it meets the floor of its own stride and
       walks on once the landing clip is over. */
    reset();
    memset(PARA_FRAMES,14,sizeof PARA_FRAMES);
    TerrainFixture scene={.has_floor=1};
    combat.police_terrain=terrain;
    combat.context=&scene;
    Gang *g=squad(0,7,1);
    GangMember *m=g->m;
    m->state=19;m->flags=0x80;m->anim=20;
    m->pos[1]=10.f;m->police.vy=-1.388888955f;
    int ticks=0;
    while(m->state==19 && ticks<20){tick(1);ticks++;assert(m->pos[1]>=0.f);}
    assert(m->state==20 && !(m->flags&0x80) && m->pos[1]==0.f);
    assert(ticks>=8 && ticks<=10); /* ten units at 1.39 a tick, one tick to take the floor */
    for(ticks=0;m->state==20 && ticks<20;ticks++)tick(1);
    assert(m->state==3 && m->pos[1]==0.f);
    memset(PARA_FRAMES,0,sizeof PARA_FRAMES);
}

/* The parachute burst's sound loops. 07ca9c keeps it in +264 from a burst's
   first shot and starts one only while that word is empty, 077638 offers it
   on every update while it plays (a transport no update offers is released),
   and it stops when the machine-gun motion laid over the burst has run past
   its last frame (07cef4), or when the gun comes down first (07cd84). The
   aim before a burst stays a one-shot. The fake answers as the sound pool
   does: a held sound that plays is kept, an ended one is let go, and a start
   on an empty or ended word begins a new one. */
static unsigned burst_token,burst_starts,burst_offers,burst_ended;
static int burst_aims;
static void burst_aim(void *context,int reference,const float *at)
{(void)context;(void)at;assert(reference==0x7000c);burst_aims++;}
static unsigned burst_voice(void *context,unsigned owner,int reference,const float *at)
{
    (void)context;(void)at;
    assert(reference==-1 || reference==0x7000d);
    if(owner) {
        assert(owner==burst_token);
        if(owner!=burst_ended){burst_offers++;return owner;}
        /* the transport has ended: another took its channel */
    }
    if(reference<0)return 0;
    burst_starts++;burst_offers++;return ++burst_token;
}
static void burst_tick(const GangMember *m,unsigned held,int offered)
{
    burst_offers=0;tick(1);
    assert(m->gun.audio_token==held);
    assert(offered ? burst_offers>0:burst_offers==0);
}
static void trooper_burst_sound(void)
{
    reset();
    memset(PARA_FRAMES,14,sizeof PARA_FRAMES);
    PARA_ATTACK[0]=1000; /* the squad gives no orders of its own here */
    PARA_ATTACK[3]=2;PARA_ATTACK[5]=1;PARA_ATTACK[7]=2;
    PARA_FIRING_FRAMES=5;
    combat.sound=burst_aim;combat.voice_sound=burst_voice;
    burst_token=burst_starts=burst_ended=0;burst_aims=0;
    Gang *g=squad(0,7,1);
    GangMember *m=g->m;
    g->flags|=2;m->state=4;m->flags|=0x80000002u;
    burst_tick(m,0,0);                   /* 07ca08: the weapon comes up with the aim's one-shot */
    assert(m->state==5 && burst_aims==1 && !burst_starts);
    burst_tick(m,0,0);
    burst_tick(m,1,1);                   /* the first shot enters the firing clip and starts the loop */
    assert(burst_starts==1 && m->anim==23 && m->police.firing && m->police.firing_frame==0);
    burst_tick(m,1,1);                   /* the second shot uses the order up */
    assert(!(m->flags&0x80000000u) && m->police.firing_frame==1);
    burst_tick(m,1,1);burst_tick(m,1,1);burst_tick(m,1,1); /* waiting for the next order */
    assert(m->police.firing_frame==4);
    burst_tick(m,0,0);                   /* past the motion's last frame, five updates after the first shot */
    assert(!m->police.firing && burst_starts==1 && m->state==5 && m->anim==23);
    burst_tick(m,0,0);
    /* A later burst finds the clip playing: the motion is laid on again and
       stepped on the same update, so its loop stops four updates on. */
    m->flags|=0x80000000u;
    burst_tick(m,2,1);
    assert(burst_starts==2 && m->police.firing && m->police.firing_frame==1);
    burst_tick(m,2,1);                   /* the second shot */
    assert(!(m->flags&0x80000000u));
    burst_tick(m,2,1);burst_tick(m,2,1);
    burst_tick(m,0,0);
    assert(!m->police.firing && burst_starts==2);
    /* A burst that comes while the loop still plays starts none; the motion
       begins again and the loop goes on to four updates after it. */
    m->flags|=0x80000000u;
    burst_tick(m,3,1);
    assert(burst_starts==3);
    burst_tick(m,3,1);burst_tick(m,3,1);
    assert(m->police.firing_frame==3);
    m->flags|=0x80000000u;
    burst_tick(m,3,1);                   /* the first shot with the loop held */
    assert(burst_starts==3 && m->police.firing_frame==1);
    burst_tick(m,3,1);burst_tick(m,3,1);burst_tick(m,3,1);
    burst_tick(m,0,0);
    assert(burst_starts==3);
    /* The gun coming down stops a loop the motion has not ended yet. */
    PARA_FIRING_FRAMES=8;
    m->flags|=0x80000000u;
    burst_tick(m,4,1);
    assert(burst_starts==4);
    g->flags&=~2u;                       /* the attack is over */
    burst_tick(m,4,1);burst_tick(m,4,1);burst_tick(m,4,1);
    assert(m->state==21 && m->police.firing && m->police.firing_frame==4);
    burst_tick(m,0,0);                   /* 07cd84: the gun comes down and the loop stops */
    assert(m->anim==24 && burst_starts==4);
    for(int i=0;i<20 && m->state==21;i++)burst_tick(m,0,0);
    assert(m->state==3);
    /* A loop that ended on its own (another sound took the channel) is let
       go and the next burst starts its own. A first shot that finds the
       loop it holds ended replaces it on that update, as 077638 has let go
       of it at the top of the update. */
    PARA_FIRING_FRAMES=5;
    g->flags|=2;m->state=4;m->flags|=0x80000002u;
    burst_tick(m,0,0);burst_tick(m,0,0);
    burst_tick(m,5,1);                   /* the first shot enters the clip again */
    assert(burst_starts==5 && burst_aims==2);
    burst_ended=5;
    burst_tick(m,0,0);                   /* the second shot; the loop has ended and is let go */
    m->flags|=0x80000000u;
    burst_tick(m,0,0);
    burst_tick(m,6,1);                   /* the next burst starts a new loop */
    assert(burst_starts==6);
    burst_tick(m,6,1);
    m->flags|=0x80000000u;
    burst_tick(m,6,1);
    burst_ended=6;
    burst_tick(m,7,1);                   /* a first shot finds its loop ended and starts another */
    assert(burst_starts==7);
    memset(PARA_FRAMES,0,sizeof PARA_FRAMES);
    memset(PARA_ATTACK,0,sizeof PARA_ATTACK);
    PARA_FIRING_FRAMES=0;
}

static void offscreen_spawn(void)
{
    /* 06dbbc uses radial range and an angle around the camera, shared by
       all members of a formation. The angular window widens close up. */
    const int kinds[]={0,6,17,21};
    const float wp[1][3]={{0.f,0.f,-30.f}};
    for(unsigned k=0;k<sizeof kinds/sizeof *kinds;k++) {
        reset();
        Gang *g=groups;
        if(kinds[k]==17)gang_spawn_patrol(g,17,wp,1,0,4,NULL);
        else if(kinds[k]==21)gang_spawn_taban(g,wp[0],0,NULL,4,NULL);
        else {
            g=squad(0,kinds[k],kinds[k]==6?1:2);
            g->flags=0x101;
            for(int i=0;i<g->nmem;i++){g->m[i].flags=0x101;g->m[i].state=1;}
            g->m[0].pos[2]=30.f; /* First squad member is behind the camera. */
        }
        assert(g->flags&0x100);
        g->state=1;
        float *pos=g->mode ? g->pos:g->m[g->nmem-1].pos;
        pos[0]=32.f;pos[2]=-30.f;
        combat.spawn_view[0]=combat.spawn_view[5]=combat.spawn_view[10]=1.f;
        combat.spawn_fov=-1;tick(1);
        assert(g->flags&0x100); /* The initial view is pending. */
        if(!g->mode)g->m[0].pos[2]=30.f;
        pos[0]=32.f;pos[1]=0.f;pos[2]=-30.f;
        combat.spawn_fov=0x3555;tick(1);
        assert((g->flags&0x100) && g->state==1);
        /* Same angle beyond the widened near field, inside the far distance. */
        if(!g->mode)g->m[0].pos[2]=30.f;
        pos[0]=160.f;pos[1]=0.f;pos[2]=-150.f;
        tick(1);
        assert(!(g->flags&0x100));
        if(!g->mode)for(int i=0;i<g->nmem;i++)assert(!(g->m[i].flags&0x100));
        pos[0]=0.f;pos[2]=-30.f;
        tick(1);
        assert(!(g->flags&0x100)); /* Returning to the cone cannot re-hide it. */
    }
}

/* Onishima (085ba0). Every number here is the fixture's own. */
static const float chief_parameters[24] = {[0] = 500, [1] = 40, [2] = 120, [3] = 2, [4] = 3, [6] = .5f, [7] = .25f,
    [8] = 60, [9] = 5, [10] = 8, [11] = 8, [12] = 1, [17] = .1f, [18] = 2, [21] = 4096};
static GNode chief_nodes[2], chief_far_node;
static GGraph chief_graph, chief_other;
static Graphs chief_routes;
static int chief_links[2] = {1, 0};
static float chief_portals[2][3] = {{50, 0, 100}, {50, 0, 100}};
static Gang *chief(int trig, const float *quad)
{
    reset();
    chief_nodes[0] = (GNode){.min = {0, -10, 0}, .max = {100, 10, 100}, .pos = {50, 0, 50}, .nlinks = 1, .link0 = 0};
    chief_nodes[1] = (GNode){.min = {0, -10, 100}, .max = {100, 10, 200}, .pos = {50, 0, 150}, .nlinks = 1, .link0 = 1};
    chief_far_node = (GNode){.min = {900, -10, 900}, .max = {990, 10, 990}, .pos = {950, 0, 950}};
    chief_graph = (GGraph){.n = 2, .nodes = chief_nodes};
    chief_other = (GGraph){.n = 1, .nodes = &chief_far_node};
    chief_routes = (Graphs){.nlinks = 2, .link = chief_links, .lpos = &chief_portals[0][0]};
    const float wp[2][3] = {{50, 0, 50}, {50, 0, 150}};
    Gang *g = groups;
    gang_spawn_patrol(g, 17, wp, 2, 0, trig, quad);
    g->par = chief_parameters; g->flags = 0; g->state = 2; g->combat = &combat;
    return g;
}
static void chief_tick(Gang *g, const GGraph *graph, int off)
{
    gang_player_graph(g, graph);
    gang_tick(g, &chief_routes, 0, player, 0, off, 0, NULL, NULL);
}
static void chief_rules(void)
{
    const float nowhere[8] = {0};
    /* 08618c looks his place up in the graph the player was last on: while
       that is another graph he has no node and waits where he stands. */
    Gang *g = chief(4, nowhere);
    memcpy(g->target, g->wp[1], 12);
    player[0] = 950; player[2] = 950;
    for (int i = 0; i < 8; i++) {
        chief_tick(g, &chief_other, 0);
        assert(g->state == 2 && g->speed == 0 && g->pos[0] == 50 && g->pos[2] == 50);
    }
    chief_tick(g, &chief_graph, 0);
    assert(g->state == 3 && g->node == 0);
    /* 0875ec: on the ring a step is the whole speed along the ground,
       whatever lean the last stride left him. */
    for (int i = 0; i < 6; i++) chief_tick(g, &chief_graph, 0);
    assert(g->state == 3 && g->speed == 2);
    g->m[0].chief.pitch = -8192;
    float from = g->pos[2];
    chief_tick(g, &chief_graph, 0);
    assert(fabsf(g->pos[0] - 50) < .001f && fabsf(g->pos[2] - from - 2) < .001f);

    /* 06e40c reads the place published: the step of this update does not
       bring the player into his sight until the next. */
    const float sight[8] = {10};
    g = chief(4, sight);
    g->state = 4; memcpy(g->target, g->wp[1], 12);
    player[0] = 50; player[2] = 62;
    for (int i = 0; i < 3; i++) chief_tick(g, &chief_graph, 0);
    assert(fabsf(g->pos[2] - 53) < .001f && g->state == 4 && !(g->flags & 0x100000));
    chief_tick(g, &chief_graph, 0);
    assert(g->state == 5 && (g->flags & 0x100000));

    /* 0866d8: the wind-up takes 54 updates. 0867d4 then marks the attack,
       and gives up on a player who has left the graph or when the order is
       no longer his; the order stays set until the recovery is over. */
    g = chief(4, nowhere);
    player[0] = 50; player[2] = 62;
    g->state = 7; g->flags = 0x100002; g->target_player = 1;
    for (int i = 0; i < 53; i++) chief_tick(g, &chief_graph, 0);
    assert(g->state == 7);
    chief_tick(g, &chief_graph, 0);
    assert(g->state == 8 && g->m[0].gun.left == 6 && !(g->flags & 0x20000));
    chief_tick(g, &chief_graph, 0);
    assert(g->state == 8 && (g->flags & 0x20000));
    chief_tick(g, &chief_graph, 1);
    assert(g->state == 9 && (g->flags & 2));
    g->state = 8; g->flags &= ~2u;
    chief_tick(g, &chief_graph, 0);
    assert(g->state == 9);
}

/* Taban (0f92b8). Every number here is the fixture's own: Onishima's two
   nodes, a level floor, and a launch list of one spot. */
static const float taban_parameters[24] = {[0] = 500, [1] = 4, [2] = 120, [3] = 2, [6] = .5f, [7] = .25f,
    [8] = 10, [11] = 3, [12] = 1, [16] = 600, [17] = .125f, [18] = 2, [21] = 4096};
static TerrainFixture taban_floor = {.has_floor = 1};
static float taban_points[2][3];
static GLaunchSpot taban_spot;
static GLaunchList taban_list;
static Gang *taban(float z, float player_z)
{
    const float nowhere[8] = {0}, place[3] = {50, 0, z};
    Gang *g = chief(4, nowhere); /* the two nodes and their portals */
    gang_spawn_taban(g, place, 0, &chief_graph, 0, NULL);
    g->par = taban_parameters; g->combat = &combat;
    g->state = 3; g->flags = 0; g->target_player = 1;
    combat.police_terrain = terrain; combat.context = &taban_floor;
    player[0] = 50; player[2] = player_z;
    return g;
}
static int load_graph_fixture(Graphs *graphs, const void *bytes, size_t length)
{
    const char *path = "launch_graph.bin";
    FILE *out = fopen(path, "wb");
    assert(out && fwrite(bytes, 1, length, out) == length && !fclose(out));
    return graphs_load(graphs, path);
}

static void taban_rules(void)
{
    /* 0fa744 moves the place he has walked to; the sweep from three above
       the feet to one below it finds the floor three quarters of the way
       along, and that is the place shown. The step that stops him is never
       swept: he is shown where the step before left him. 0f9f64 measures
       its reach from there, so a player the step brought inside it is still
       outside, and the whip is out for a single update. */
    Gang *g = taban(20, 80);
    for (int i = 0; i < 35; i++) { chief_tick(g, &chief_graph, 0); assert(g->state == 5 || (i == 0 && g->state == 3) || g->state == 5); }
    assert(g->state == 5 && fabsf(g->pos[2] - 67.25f) < .001f);
    chief_tick(g, &chief_graph, 0);
    assert(g->state == 7 && g->speed == 0 && (g->flags & 2));
    assert(fabsf(g->pos[2] - 68.75f) < .001f && fabsf(g->m[0].chief.want[2] - 70.75f) < .001f);
    int waited = 0;
    while (g->state == 7 && waited < 40) { chief_tick(g, &chief_graph, 0); waited++; assert(combat.report == 1); }
    assert(g->state == 8 && fabsf(g->pos[2] - 68.75f) < .001f);
    chief_tick(g, &chief_graph, 0);
    assert(g->state == 9 && (g->flags & 0x20000));

    /* 0faf64 / 0fa0f8: out of breath after parameter +0 updates on the move.
       He walks on while he slows, and stands parameter +4 updates and one. */
    g = taban(20, 80);
    g->state = 5; g->speed = 2; g->cnt = 500;
    chief_tick(g, &chief_graph, 0);
    assert(g->state == 10 && (g->flags & 0x10000) && g->saved == 5 && g->cnt == 0);
    for (int i = 0; i < 4; i++) { chief_tick(g, &chief_graph, 0); assert(g->state == 10); }
    assert(fabsf(g->pos[2] - 23.75f) < .001f);
    chief_tick(g, &chief_graph, 0);
    assert(g->state == 5 && !(g->flags & 0x10000));

    /* 0fafb8: on a ring, inside a launch spot, he leaps for the spot's last
       landing point. 0fa2bc: 20 above the higher end, so many updates up and
       down as the fall law takes rounded up, the way across shared out over
       them; 0fa4dc: down when a sweep finds the floor. */
    taban_points[0][0] = 10; taban_points[0][1] = 0; taban_points[0][2] = 150;
    taban_points[1][0] = 50; taban_points[1][1] = 0; taban_points[1][2] = 160;
    taban_spot = (GLaunchSpot){.pos = {50, 0, 60}, .radius = 5, .ntargets = 2, .targets = &taban_points[0][0]};
    taban_list = (GLaunchList){.n = 1, .spot = &taban_spot};
    g = taban(20, 180);
    combat.launch = &taban_list;
    chief_tick(g, &chief_graph, 0);
    assert(g->state == 4);
    int walked = 0;
    while (g->state == 4 && walked < 80) { chief_tick(g, &chief_graph, 0); walked++; }
    /* The update that finds the spot only chooses; the leap is set up on
       the next, from the place shown then. */
    assert(g->state == 13 && g->pos[2] > 55 && g->pos[2] < 58);
    chief_tick(g, &chief_graph, 0);
    assert(g->state == 14 && g->pos[2] > 55 && g->pos[2] < 58);
    assert(g->m[0].chief.jump[0] == 50 && g->m[0].chief.jump[2] == 160);
    float across = 160 - g->pos[2], pace = across / 36;
    assert(fabsf(g->speed - pace) < .0001f && fabsf(g->m[0].chief.jump_vy - 2.125f) < .0001f);
    assert(fabsf(g->m[0].chief.jump_dir[0]) < .0001f && fabsf(g->m[0].chief.jump_dir[2] - 1) < .0001f);
    int air = 0; float top = 0;
    while (g->state == 14 && air < 80) { chief_tick(g, &chief_graph, 0); air++; if (g->pos[1] > top) top = g->pos[1]; }
    /* The first step was the launch's own; the floor is one update past the count. */
    assert(g->state == 15 && air == 37 && fabsf(top - 21.375f) < .001f);
    assert(g->pos[1] == 0 && g->vy == 0 && g->pos[2] > 160 && g->pos[2] < 160 + pace);
    int landing = 0;
    while (g->state == 15 && landing < 40) { chief_tick(g, &chief_graph, 0); landing++; }
    assert(g->state == 3 || g->state == 5);

    /* 1043bc: only a landing point straight behind the way his last leap
       went is passed over. */
    taban_points[1][2] = 120;
    g = taban(56, 180);
    combat.launch = &taban_list;
    g->m[0].chief.jump_dir[2] = -1;
    chief_tick(g, &chief_graph, 0);
    assert(g->state == 4 && g->pos[2] == 56);
    chief_tick(g, &chief_graph, 0);
    assert(g->state == 13 && g->m[0].chief.jump[0] == 10 && g->m[0].chief.jump[2] == 150);
    taban_spot.ntargets = 1; taban_spot.targets = &taban_points[1][0];
    g = taban(56, 180);
    combat.launch = &taban_list;
    g->m[0].chief.jump_dir[2] = -1;
    chief_tick(g, &chief_graph, 0);
    chief_tick(g, &chief_graph, 0);
    assert(g->state == 4);
    /* No list chosen (2c55a8 clear): he walks through the spot. */
    g = taban(56, 180);
    chief_tick(g, &chief_graph, 0);
    chief_tick(g, &chief_graph, 0);
    assert(g->state == 4);

    /* The launch lists follow the links in a set's graph file. A tail that
       does not add up is left out and the graphs still load. */
    {
        unsigned char file[160]; unsigned n = 0;
        #define PUT32(v) do { unsigned value_ = (v); memcpy(file + n, &value_, 4); n += 4; } while (0)
        #define PUTF(v) do { float value_ = (v); memcpy(file + n, &value_, 4); n += 4; } while (0)
        memcpy(file, "GRA1", 4); n = 4; PUT32(6);
        for (int a = 0; a < 6; a++) PUT32(0);
        PUT32(0);
        memcpy(file + n, "LNC1", 4); n += 4; PUT32(1);
        PUT32(2);
        PUTF(1); PUTF(2); PUTF(3); PUTF(4); PUT32(1); PUTF(5); PUTF(6); PUTF(7);
        PUTF(8); PUTF(9); PUTF(10); PUTF(11); PUT32(2); PUTF(12); PUTF(13); PUTF(14); PUTF(15); PUTF(16); PUTF(17);
        #undef PUT32
        #undef PUTF
        Graphs loaded; memset(&loaded, 0, sizeof loaded);
        assert(load_graph_fixture(&loaded, file, n) == 0);
        const GLaunchList *list = graphs_launch(&loaded, 0);
        assert(list && list->n == 2 && !graphs_launch(&loaded, 1) && !graphs_launch(&loaded, -1));
        assert(list->spot[0].pos[2] == 3 && list->spot[0].radius == 4 && list->spot[0].ntargets == 1 && list->spot[0].targets[1] == 6);
        assert(list->spot[1].pos[0] == 8 && list->spot[1].radius == 11 && list->spot[1].ntargets == 2 && list->spot[1].targets[5] == 17);
        assert(load_graph_fixture(&loaded, file, n - 8) == 0 && !graphs_launch(&loaded, 0));

        /* A complete base graph without an optional tail: one graph in
           area zero, one node, one link. Truncation anywhere in the base
           must fail cleanly, including after a successful load. */
        unsigned base[38] = {0};
        memcpy(base, "GRA1", 4);
        base[1] = 6;
        base[2] = 1;  /* area zero graph count */
        base[3] = 1;  /* graph node count, followed by transform */
        base[26] = 1; /* node link count */
        base[33] = 1; /* total links after five empty areas */
        assert(load_graph_fixture(&loaded, base, sizeof base) == 0);
        assert(loaded.area[0].g[0].n == 1 && loaded.nlinks == 1 && !loaded.nlaunch);
        for (size_t length = 0; length < sizeof base; length++) {
            assert(load_graph_fixture(&loaded, base, length) < 0);
            assert(!loaded.nlinks && !loaded.area[0].g);
        }
        base[27] = 1; /* link[1] lies beyond the one-entry table */
        assert(load_graph_fixture(&loaded, base, sizeof base) < 0);
        assert(load_graph_fixture(&loaded, file, n) == 0 && graphs_launch(&loaded, 0));
        graphs_free(&loaded);
    }
}

/* Tanks (leader 0a3844, tank 0a1a44, parked tank 0a1f28). The routes, the
   floors and the player's places are the fixture's own. */
typedef struct { int has_floor, has_roof; float floor, roof; } TankGround;
static void tank_ground(void *context, const float *a, const float *b, RivalTerrain *out)
{
    const TankGround *s = context;
    memset(out, 0, sizeof *out);
    float level;
    if (s->has_roof && a[1] >= s->roof && b[1] <= s->roof) level = s->roof;
    else if (s->has_floor && a[1] >= s->floor && b[1] <= s->floor) level = s->floor;
    else return;
    float k = a[1] == b[1] ? 0 : (a[1] - level) / (a[1] - b[1]);
    out->hit = out->floor = 1;
    for (int i = 0; i < 3; i++) out->point[i] = a[i] + (b[i] - a[i]) * k;
    out->point[1] = out->height = level;
}
static const int tank_marks[4] = {0x10011, 1, 1, 1}; /* a control point that names one tank, then three route points */
static Gang *tanks(const float (*route)[3], const float *stretch, TankGround *ground)
{
    static const float pace[4] = {1, 1, 1, 1}, nowhere[8] = {0};
    reset();
    Gang *g = groups;
    gang_spawn_tank(g, route, pace, stretch, tank_marks, 4, 4, nowhere);
    g->combat = &combat; combat.patcar_terrain = tank_ground; combat.context = ground;
    return g;
}
static void tank_step(Gang *g) { gang_tick(g, &graphs, 0, player, 0, 1, 0, NULL, NULL); }
/* Start it and drive until the update on which it decides at its first point. */
static void tank_to_first_point(Gang *g)
{
    g->flags |= 0x1000;
    int ticks = 0;
    do tank_step(g); while (g->state != 2 && ++ticks < 400);
    assert(g->state == 2);
    tank_step(g);
}
static void tank_rules(void)
{
    const float square[4][3] = {{0, 0, 0}, {0, 0, 200}, {200, 0, 200}, {200, 0, 0}};
    const float sides[4] = {0, 200, 200, 283};
    TankGround ground = {.has_floor = 1, .has_roof = 1, .floor = -.5f, .roof = 20};
    Gang *g = tanks(square, sides, &ground);
    GangMember *m = g->m;
    player[0] = 3000; player[2] = 3000;

    /* It waits for its trigger; its tank waits for it. */
    tank_step(g);
    assert(g->state == 1 && (g->flags & 1) && g->pos[2] == 0 && (m->flags & 0x101) == 0x101);
    g->flags |= 0x1000;
    tank_step(g);
    assert(g->state == 3 && !(g->flags & 0x101) && m->state == 2 && !(m->flags & 0x101));
    /* The first sweep goes straight down: it lands on the floor half a
       unit below its record's place before it moves, under a roof that a
       search from far above would have found first. */
    tank_step(g);
    assert(g->pos[0] == 0 && g->pos[1] == -.5f && g->pos[2] == 0 && g->vy == -.5f);
    /* It reaches four thirds of its speed ahead and stands where the sweep
       from five above its place to two below that point meets the floor.
       The drop it took is carried into the first reach. */
    tank_step(g);
    assert(fabsf(g->pos[2] - 4.f / 3 * 5 / 7.5f) < 1e-5f && g->pos[1] == -.5f && g->vy == 0);
    float last = g->pos[2];
    tank_step(g);
    assert(fabsf(g->pos[2] - last - 4.f / 3 * 5 / 7) < 1e-5f);

    /* The tank stays where it is while its point is inside the arrival
       radius, and starts once the leader is farther ahead than that. */
    int ticks = 0;
    while (m->speed == 0 && ticks++ < 100) {
        assert(m->pos[0] == 0 && m->pos[2] == 0);
        tank_step(g);
    }
    assert(ticks < 100 && g->pos[2] - m->pos[2] >= 30 && g->pos[2] - m->pos[2] < 31);
    /* It had come to idle while it stood; with speed it plays its start,
       and then it rolls. */
    assert(m->anim == 1 && m->frame == 0);
    /* What it drove is shown an update later, and a little farther on:
       by the same length whatever its speed. */
    assert(m->pos[2] == 0 && m->tank.walk[2] > 0);
    float drove = m->tank.walk[2], slow = m->speed;
    tank_step(g);
    float gain = m->pos[2] - drove;
    assert(gain > 0 && gain < .1f && m->pos[1] == -.5f);
    for (int i = 0; i < 12; i++) tank_step(g);
    assert(m->speed > slow * 3);
    drove = m->tank.walk[2];
    tank_step(g);
    assert(fabsf(m->pos[2] - drove - gain) < 1e-4f);
    for (int i = 0; i < 30 && m->anim != 2; i++) tank_step(g);
    assert(m->anim == 2 && m->speed != 0);

    /* Inside the radius it brakes and goes on rolling while it does. */
    for (ticks = 0; !(m->flags & 0x40) && ticks < 200; ticks++) tank_step(g);
    assert((m->flags & 0x40) && m->speed > 0);
    drove = m->tank.walk[2];
    float pace = m->speed;
    tank_step(g);
    assert(m->speed < pace && m->speed > 0 && fabsf(m->tank.walk[2] - drove - gain - m->speed) < 1e-4f);

    /* It climbs a step lower than its reach, keeps its height where there
       is no floor at any depth, and falls to a floor far below. */
    ground.floor = 2.5f;
    for (int i = 0; i < 3; i++) tank_step(g);
    assert(m->pos[1] == 2.5f);
    ground.has_floor = 0;
    for (int i = 0; i < 3; i++) tank_step(g);
    assert(m->pos[1] == 2.5f);
    ground.has_floor = 1; ground.floor = -100;
    for (int i = 0; i < 4; i++) tank_step(g);
    assert(m->pos[1] < 2.5f && m->pos[1] > -100);

    /* Told to leave it drives on until the camera's cone has missed every
       tank, and then the group goes. */
    ground.floor = -.5f;
    g = tanks(square, sides, &ground);
    m = g->m;
    g->flags |= 0x1000;
    for (int i = 0; i < 60; i++) tank_step(g);
    g->flags |= 0x10;
    last = g->pos[2];
    for (int i = 0; i < 40; i++) { tank_step(g); assert(g->active && g->state == 7 && !(g->flags & 0x20)); }
    assert(g->pos[2] > last + 30);
    m->flags |= 0x10000;
    tank_step(g);
    assert(g->flags & 0x20);
    tank_step(g);
    assert(!g->active);
    /* One that still waits for its trigger goes at once. */
    g = tanks(square, sides, &ground);
    g->flags |= 0x10;
    for (int i = 0; i < 3; i++) tank_step(g);
    assert(!g->active);

    /* The route point nearest the player is measured in space. Here the
       point ahead is the nearest that way, though another lies right
       beside the player on the map: the leader waits, and looks again
       every thirty updates. */
    const float tall[4][3] = {{0, 0, 0}, {0, 0, 200}, {2000, 3000, 200}, {2000, 0, -3000}};
    const float far_sides[4] = {0, 2000, 4000, 3600};
    g = tanks(tall, far_sides, &ground);
    player[0] = 1990; player[1] = 0; player[2] = 190;
    tank_to_first_point(g);
    assert(g->state == 4 && g->wpi == 1);
    last = g->pos[2];
    for (int i = 0; i < 31; i++) tank_step(g);
    assert(g->state == 2 && g->pos[2] == last);
    tank_step(g);
    assert(g->state == 4);
    /* With the player up at the far point it goes on, turning as it
       drives, by the same angle each update. */
    player[0] = 2000; player[1] = 3000; player[2] = 200;
    for (int i = 0; i < 32; i++) tank_step(g);
    assert(g->state == 3 && g->wpi == 2 && g->tank.yaw == 0);
    tank_step(g);
    int turn = g->tank.yaw;
    assert(turn > 0 && turn < 0x2000);
    tank_step(g);
    assert(g->tank.yaw == 2 * turn);

    /* Whether it stops to turn its tanks round is read off the heading it
       has, not off the turn to come (the original compares the heading
       with a field it never writes). Facing the far side of the compass
       it stops, with the next point straight ahead... */
    const float south[4][3] = {{0, 0, 0}, {0, 0, -200}, {0, 0, -2000}, {1500, 0, -1000}};
    const float south_sides[4] = {0, 1800, 1800, 1700};
    g = tanks(south, south_sides, &ground);
    m = g->m;
    player[0] = 0; player[1] = 0; player[2] = -2000;
    tank_to_first_point(g);
    assert(g->state == 5 && g->wpi == 2);
    tank_step(g);
    assert(g->speed == 0 && (m->flags & 0x20000));
    for (ticks = 0; g->state == 5 && ticks < 300; ticks++) { assert(g->speed == 0); tank_step(g); }
    assert(g->state == 3 && !(m->flags & 0x20000));
    last = g->pos[2];
    for (int i = 0; i < 20; i++) tank_step(g);
    assert(g->pos[2] < last);
    /* ...and facing the near side it drives on, with the next point
       right behind it. */
    const float back[4][3] = {{0, 0, 0}, {0, 0, 200}, {0, 0, -2000}, {1500, 0, -1000}};
    const float back_sides[4] = {0, 2200, 1800, 1900};
    g = tanks(back, back_sides, &ground);
    player[0] = 0; player[1] = 0; player[2] = -2000;
    tank_to_first_point(g);
    assert(g->state == 3 && g->wpi == 2 && g->tank.yaw == 0);
    tank_step(g);
    assert(abs(g->tank.yaw) == turn);

    /* A waiting leader is not started in the camera's sight inside eight
       hundred units, whatever its trigger says. */
    const float ahead[4][3] = {{0, 0, -700}, {0, 0, -900}, {200, 0, -900}, {200, 0, -700}};
    g = tanks(ahead, sides, &ground);
    player[0] = 3000; player[1] = 0; player[2] = 3000;
    combat.spawn_view[0] = combat.spawn_view[5] = combat.spawn_view[10] = 1;
    combat.spawn_fov = 0x3555;
    g->flags |= 0x1000;
    for (int i = 0; i < 3; i++) tank_step(g);
    assert(g->state == 1 && (g->flags & 0x100));
    combat.spawn_view[10] = -1; /* the camera turned away */
    tank_step(g);
    assert(g->state == 3 && !(g->flags & 0x101));

    /* A parked tank's state sees the end of its firing clip on the update
       after the clip's last. */
    EnemyTank parked = {.state = 4};
    unsigned orders = 0x142;
    int yaw = 0, clip = 7;
    float frame = 30;
    assert(!enemy_tank_tick(&parked, &orders, 1, 300, 0, &yaw, &clip, &frame));
    assert(parked.state == 4 && clip == 0 && (orders & 2));
    assert(!enemy_tank_tick(&parked, &orders, 1, 300, 0, &yaw, &clip, &frame));
    assert(parked.state == 3 && !(orders & 2));
}

/* A tank's solid and body (0a2ff4). The box and its attribute are the
   fixture's own. */
static struct { int calls, attribute; float corners[8][3], centre[3], previous[3]; } tank_hit;
static int tank_impact(void *context, const float corners[8][3], const float centre[3], const float previous[3], int attribute)
{
    (void)context;
    tank_hit.calls++; tank_hit.attribute = attribute;
    memcpy(tank_hit.corners, corners, sizeof tank_hit.corners);
    memcpy(tank_hit.centre, centre, 12); memcpy(tank_hit.previous, previous, 12);
    return 1;
}
static void tank_body_rules(void)
{
    static const TankSolidShape shape = {.attribute = 7,
        .box = {{-2, 0, -3}, {-2, 4, -3}, {-2, 4, 5}, {-2, 0, 5}, {2, 0, -3}, {2, 4, -3}, {2, 4, 5}, {2, 0, 5}}};
    const float square[4][3] = {{0, 0, 0}, {0, 0, 200}, {200, 0, 200}, {200, 0, 0}};
    const float sides[4] = {0, 200, 200, 283};
    TankGround ground = {.has_floor = 1, .floor = 0};
    Gang *g = tanks(square, sides, &ground);
    GangMember *m = g->m;
    combat.patcar_impact = tank_impact; combat.tank_shape = &shape;
    memset(&tank_hit, 0, sizeof tank_hit);
    /* A tank that waits hidden has neither, with the player right beside it. */
    player[0] = 10; player[1] = 0; player[2] = 10;
    tank_step(g);
    assert((m->flags & 0x101) && !m->tank.solid && !m->tank.body && !tank_hit.calls);
    /* Let out, it stands while its leader goes ahead: it wants its solid
       on every update and registers no body. */
    g->flags |= 0x1000;
    tank_step(g);
    assert(!(m->flags & 0x101) && m->speed == 0);
    int ticks = 0;
    while (m->speed == 0 && ticks++ < 100) { assert(m->tank.solid == 1 && !m->tank.body); tank_step(g); }
    assert(ticks > 3 && ticks < 100);
    /* With speed it is a body instead: its box where it stands, turned as
       it is, with its attribute. The first registration has not moved. */
    assert(tank_hit.calls == 1 && tank_hit.attribute == 7 && !m->tank.solid && m->tank.body == 1);
    assert(!memcmp(tank_hit.centre, m->pos, 12) && !memcmp(tank_hit.previous, m->pos, 12) && m->yaw == 0);
    for (int i = 0; i < 8; i++)
        for (int k = 0; k < 3; k++) assert(tank_hit.corners[i][k] == shape.box[i][k] + m->pos[k]);
    /* The next one came from the place shown before the update. */
    float before[3];
    for (int i = 0; i < 3; i++) {
        memcpy(before, m->pos, 12);
        tank_step(g);
        assert(tank_hit.calls == 2 + i && !memcmp(tank_hit.previous, before, 12) && !memcmp(tank_hit.centre, m->pos, 12));
    }
    assert(m->pos[2] > before[2]);
    /* Turned, the box turns with it: its front face is ahead of the tank
       by the heading its update left it with, its right side to the right. */
    m->yaw = 1.57079637f;
    tank_step(g);
    assert(m->yaw > 0.5f);
    float ahead[2] = {sinf(m->yaw), cosf(m->yaw)}, front[3] = {0}, right[3] = {0};
    for (int i = 0; i < 8; i++)
        for (int k = 0; k < 3; k++) {
            if (shape.box[i][2] == 5) front[k] += tank_hit.corners[i][k] * .25f;
            if (shape.box[i][0] == 2) right[k] += tank_hit.corners[i][k] * .25f;
        }
    assert(fabsf(front[0] - (m->pos[0] + 5 * ahead[0])) < 1e-3f && fabsf(front[2] - (m->pos[2] + 5 * ahead[1])) < 1e-3f);
    assert(fabsf(front[1] - (m->pos[1] + 2)) < 1e-3f);
    assert(fabsf(right[0] - (m->pos[0] + ahead[0] + 2 * ahead[1])) < 1e-3f && fabsf(right[2] - (m->pos[2] + ahead[1] - 2 * ahead[0])) < 1e-3f);
    /* Fifty units from the player, measured in space, it has neither;
       back inside, the body starts anew. */
    int calls = tank_hit.calls;
    player[1] = 60;
    for (int i = 0; i < 3; i++) { tank_step(g); assert(tank_hit.calls == calls && !m->tank.solid && !m->tank.body); }
    player[1] = 0;
    tank_step(g);
    assert(tank_hit.calls == calls + 1 && !memcmp(tank_hit.previous, tank_hit.centre, 12));
    /* A mission without the prepared shape has no tank body at all. */
    combat.tank_shape = NULL;
    tank_step(g);
    assert(tank_hit.calls == calls + 1 && !m->tank.solid && !m->tank.body);

    /* 0a0bfc: the aim replaces the turret's own key and makes its angle
       count; none leaves the pose as the clip made it. */
    int angles[3] = {5, 6, 7};
    unsigned evaluation = 0x16;
    enemy_tank_turret(angles, &evaluation, 0);
    assert(angles[0] == 5 && angles[1] == 6 && angles[2] == 7 && evaluation == 0x16);
    enemy_tank_turret(angles, &evaluation, -300);
    assert(angles[0] == 0 && angles[1] == -300 && angles[2] == 0 && evaluation == 0x14 && ENEMY_TANK_TURRET == 1);
}

/* Jetpack squads: a loop of six route points; the first names two members.
   Each leg's length stands beside the point it leaves. */
static const float rocket_route[6][3] = {{0, 50, 0}, {0, 50, 100}, {0, 50, 200}, {0, 50, 300}, {100, 50, 300}, {100, 50, 0}};
static const float rocket_legs[6] = {100, 100, 100, 100, 300, 100};
static Gang *rockets(int index, int kind, const float *seen_from)
{
    static const float pace[6] = {2, 2, 2, 2, 2, 2}, nowhere[8] = {0};
    static const int marks[6] = {0x20001, 1, 1, 1, 1, 1};
    Gang *g = &groups[index];
    gang_spawn_rocket(g, kind, rocket_route, pace, rocket_legs, marks, 6, 4, nowhere, seen_from);
    g->combat = &combat;
    return g;
}
static void rocket_step(Gang *g) { gang_tick(g, &graphs, 0, player, 0, 1, 0, NULL, NULL); }
static int rocket_rays;
static int rocket_wall(void *context, const float *from, const float *to, unsigned mask, float *hit)
{
    (void)context; (void)to; (void)mask;
    ++rocket_rays;
    memcpy(hit, from, 12);
    return 1;
}
static void rocket_rules(void)
{
    const float by_the_last[3] = {100, 50, 10}, by_the_second[3] = {0, 50, 110}, far_off[3] = {900, 50, 0};
    reset();
    /* 097230: the first leg goes the shorter way round to the route point
       nearest to where the player stands when the squad is made. */
    Gang *g = rockets(0, 8, by_the_last);
    assert(g->nmem == 2 && g->burst_left == -1 && g->wpi == 5);
    g = rockets(0, 8, by_the_second);
    assert(g->burst_left == 1 && g->wpi == 1);

    /* 0970b4: a squad told to leave that the camera does not see goes at once. */
    memcpy(player, far_off, 12);
    for (int i = 0; i < g->nmem; i++) g->m[i].flags |= 0x200000;
    g->flags |= 0x10;
    rocket_step(g);
    assert((g->flags & 0x20) && (g->m[0].flags & 0x20) && (g->m[1].flags & 0x20));
    rocket_step(g);
    assert(!g->active);

    /* One in sight stops where it is, without the braking run its request
       asks for; its members hear of it on the 61st update, and then it
       rises until none of them is in sight. */
    g = rockets(0, 8, by_the_second);
    g->flags |= 0x1000;
    for (int i = 0; i < 20; i++) rocket_step(g);
    assert(g->state == 2 && g->pos[2] > 10 && g->speed == 2);
    float held[3];
    memcpy(held, g->pos, 12);
    g->flags |= 0x10;
    for (int i = 0; i < 61; i++) {
        rocket_step(g);
        assert(!memcmp(held, g->pos, 12));
        assert(!(g->m[0].flags & 0x10) == (i < 60) && !(g->m[1].flags & 0x10) == (i < 60));
    }
    rocket_step(g);
    assert(g->pos[0] == held[0] && g->pos[2] == held[2] && fabsf(g->pos[1] - held[1] - 6.4815f) < .001f);
    rocket_step(g);
    assert(fabsf(g->pos[1] - held[1] - 12.963f) < .001f && g->active && !(g->flags & 0x20));
    for (int i = 0; i < g->nmem; i++) g->m[i].flags |= 0x200000;
    rocket_step(g);
    assert(g->flags & 0x20);
    rocket_step(g);
    assert(!g->active);

    /* 098a08: by the player it weighs its heading against the player's
       velocity; a player who stands still counts as going its way. */
    static const struct { float z, vz; int state; } choice[] = {
        {100, 0, 8}, {100, 1, 8}, {100, -1, 5}, {-100, 0, 6}, {-100, 1, 6}, {-100, -1, 7}};
    for (unsigned i = 0; i < sizeof choice / sizeof *choice; i++) {
        g = rockets(0, 8, by_the_second);
        g->flags = 0;
        g->state = 3;
        player[0] = 0; player[1] = 50; player[2] = choice[i].z;
        combat.velocity[2] = choice[i].vz;
        rocket_step(g);
        assert(g->state == choice[i].state);
    }
    combat.velocity[2] = 0;

    /* 0742a0: one squad of a type attacks at a time. A squad that finds
       another of its type at it gives its turn up. */
    memcpy(player, far_off, 12);
    Gang *first = rockets(0, 8, far_off), *second = rockets(1, 8, far_off);
    first->flags |= 2; first->fire_state = 3;
    second->flags |= 2; second->fire_state = 1; second->fire_clock = 30;
    tick(2);
    assert((first->flags & 2) && !(second->flags & 2) && second->fire_state == 1);
    /* A squad of another type is no rival. */
    first = rockets(0, 24, far_off);
    first->flags |= 2; first->fire_state = 3;
    second->flags |= 2; second->fire_clock = 30;
    tick(2);
    assert((second->flags & 2) && second->fire_state == 2);

    /* 09a660: a landing member casts no ray of its own; it comes down onto
       the place it is sent to. */
    reset();
    memcpy(player, far_off, 12);
    g = rockets(0, 24, far_off);
    rocket_rays = 0;
    gang_heli_probe = rocket_wall;
    rocket_step(g);
    GangMember *m = g->m;
    float spot[3];
    memcpy(spot, m->pos, 12);
    m->state = 9; m->anim = 4; m->frame = 0;
    m->pos[1] += 5; m->solo.pending[1] = spot[1] + 2;
    rocket_step(g);
    rocket_step(g);
    gang_heli_probe = NULL;
    assert(m->state == 9 && m->pos[1] == spot[1] && rocket_rays == 0);
    reset();
}

/* A helicopter on four route points, 400 apart at the nearest. */
static Gang *helicopter(void)
{
    static const float route[4][3] = {{0, 100, 0}, {0, 100, 400}, {400, 100, 400}, {400, 100, 0}};
    static const float pace[4] = {3, 3, 3, 3}, legs[4] = {400, 400, 400, 400}, nowhere[8] = {0};
    static const int marks[4] = {0x10010, 1, 1, 1};
    Gang *g = &groups[0];
    reset();
    gang_spawn_heli(g, 15, route, pace, legs, marks, 4, 4, nowhere);
    g->combat = &combat;
    return g;
}
static void heli_step(Gang *g) { gang_tick(g, &graphs, 0, player, 0, 1, 0, NULL, NULL); }
static unsigned gun_loops, gun_launches, gun_last, gun_follows, gun_kept, gun_loop_ended;
static unsigned gun_shot(void *context, const float *from, const float *to, int kind, int mode)
{ (void)context; (void)from; (void)to; (void)kind; (void)mode; return 0; }
static int gun_mount(void *context, const void *group, int index, float *place)
{ (void)context; (void)index; memcpy(place, ((const Gang *)group)->pos, 12); return 1; }
/* The gun's word, answered as the sound pool does: a follow (-1) keeps a
   sound that plays and lets go of one that ended (it ran out, or another
   sound took its channel); a start of the gun's loop or a launch's sound
   keeps one that plays and otherwise begins its own. */
static unsigned gun_voice(void *context, unsigned owner, int reference, const float *place)
{
    (void)context; (void)place;
    assert(reference == -1 || reference == 0xf0000 || reference == 0xf0001);
    if (owner) {
        assert(owner == gun_last);
        if (owner != gun_loop_ended) {
            if (reference == -1) gun_follows++; else gun_kept++;
            return owner;
        }
    }
    if (reference == -1) return 0;
    if (reference == 0xf0000) gun_loops++; else gun_launches++;
    return ++gun_last;
}
static void gun_count_reset(void) { gun_loops = gun_launches = gun_last = gun_follows = gun_kept = gun_loop_ended = 0; }
static EnemyGun *gun_up(Gang **out)
{
    Gang *g = helicopter();
    combat.shot = gun_shot; combat.anchor = gun_mount; combat.voice_sound = gun_voice;
    gun_count_reset();
    g->state = 13; g->flags = 0x2040000; g->speed = 0;
    player[0] = 0; player[1] = 60; player[2] = 50;
    heli_step(g); heli_step(g);
    assert(g->fire_state == 1 && g->m[0].gun.audio_token == 1);
    *out = g;
    return &g->m[0].gun;
}
static void heli_rules(void)
{
    /* The clip that begins a strafing run has 30 frames. The clip after it
       is asked for on the update after the last frame was shown, and the
       run's second state begins one update later still. */
    Gang *g = helicopter();
    g->flags = 0x100000; g->state = 8; g->unit_state = 1; g->m[0].frame = 0;
    for (int update = 1; update <= 29; update++) heli_step(g);
    assert(g->state == 8 && g->unit_state == 1 && g->m[0].frame == 29);
    heli_step(g);
    assert(g->state == 8 && g->unit_state == 2);
    heli_step(g);
    assert(g->state == 9);

    /* Once the run's mark is gone the nose is level at once and the
       helicopter leaves the ground: it rises by its speed on each of the 22
       updates the closing clip (21 frames) and the hand-over take, on top
       of the heading it had over the ground. */
    g = helicopter();
    g->flags = 0; g->state = 9; g->unit_state = 2; g->speed = 3; g->heli_angles[0] = 700;
    heli_step(g);
    assert(g->state == 10 && g->unit_state == 3 && g->heli_angles[0] == 0 && g->dir[1] == 1);
    float height = g->pos[1], along = g->pos[2], ahead = g->dir[2];
    assert(ahead > .99f);
    for (int update = 1; update <= 21; update++) {
        heli_step(g);
        assert(g->state == 10 && g->heli_angles[0] == 0);
        assert(fabsf(g->pos[1] - (height + 3 * update)) < .001f);
    }
    assert(g->unit_state == 0);
    heli_step(g);
    assert(g->state == 2 && fabsf(g->pos[1] - (height + 66)) < .001f);
    assert(fabsf(g->pos[2] - (along + 66 * ahead)) < .01f);

    /* While no other clip plays: level in a hover, the forward clip from
       2.3148 a tick up, and a share of it by the speed in between. */
    g->speed = 0; assert(gang_heli_cruise(g) == 0);
    g->speed = 1.157407405f; assert(fabsf(gang_heli_cruise(g) - .5f) < .0001f);
    g->speed = 2.31481481f; assert(gang_heli_cruise(g) == 1);
    g->speed = 3.7f; assert(gang_heli_cruise(g) == 1);

    /* The gun. The update that finds the player in reach and ahead only
       raises the gun's bit; the burst and its loop begin on the update
       after it. */
    g = helicopter();
    combat.shot = gun_shot; combat.anchor = gun_mount; combat.voice_sound = gun_voice;
    gun_count_reset();
    g->state = 13; g->flags = 0x2040000; g->speed = 0;
    player[0] = 0; player[1] = 60; player[2] = 50;
    heli_step(g);
    assert((g->flags & 0x400000) && g->fire_state == 0 && gun_loops == 0);
    heli_step(g);
    EnemyGun *gun = &g->m[0].gun;
    assert((g->flags & 0x400000) && g->fire_state == 1 && gun_loops == 1 && gun->audio_token == 1);
    /* 0a5da4 follows the loop on every update while the burst goes on, the
       one that started it included. */
    assert(gun_follows == 1);
    heli_step(g); heli_step(g);
    assert(g->fire_state == 1 && gun->audio_token == 1 && gun_follows == 3);
    /* 0a79bc stops it after the burst's last shot: that update does not
       offer it, so it is released at the update's end. The cooldown's return
       to firing (0a7bd4) starts none: the later bursts of an engagement have
       no loop. */
    gun->left = 1; gun->delay = 1;
    heli_step(g);
    assert(g->fire_state == 2 && gun->audio_token == 0 && gun_loops == 1 && gun_follows == 3);
    gun->delay = 1;
    heli_step(g);
    assert(g->fire_state == 1 && gun->audio_token == 0 && gun_loops == 1);
    /* A police attack stops it at once. */
    gun = gun_up(&g);
    unsigned follows = gun_follows;
    combat.police_attack = 1;
    heli_step(g);
    combat.police_attack = 0;
    assert(g->fire_state == 2 && gun->audio_token == 0 && gun_follows == follows);
    /* One that has ended (another sound took its channel) is let go. */
    gun = gun_up(&g);
    gun_loop_ended = 1;
    heli_step(g);
    assert(g->fire_state == 1 && gun->audio_token == 0 && gun_loops == 1);
    /* 0a70e8: a launch keeps its sound in the gun's word, so a gun that
       comes up while it plays adds no loop; the burst goes on without one
       once the launch's sound has run out. */
    for (int ended = 0; ended <= 1; ended++) {
        g = helicopter();
        combat.shot = gun_shot; combat.anchor = gun_mount; combat.voice_sound = gun_voice;
        gun_count_reset();
        g->state = 7; g->flags = 0x20c0000; g->speed = 0;
        g->heli_missile_delay = 1; g->heli_missile_left = 1;
        player[0] = 0; player[1] = 60; player[2] = 50;
        gun = &g->m[0].gun;
        heli_step(g);
        assert(gun_launches == 1 && gun->audio_token == 1 && g->state == 2 && (g->flags & 0x400000));
        if (ended) {
            /* A gun that comes up as the launch's sound has just run out
               starts its loop: 0a5da4 has let go of the sound at the top of
               that update. */
            gun_loop_ended = 1;
            heli_step(g);
            assert(g->fire_state == 1 && gun->audio_token == 2 && gun_loops == 1);
            continue;
        }
        heli_step(g);
        assert(g->fire_state == 1 && gun->audio_token == 1 && gun_loops == 0 && gun_kept == 1);
        gun_loop_ended = 1;
        heli_step(g);
        assert(g->fire_state == 1 && gun->audio_token == 0 && gun_loops == 0);
    }
    /* Out of reach it is not raised at all. */
    g = helicopter();
    combat.shot = gun_shot; combat.anchor = gun_mount; combat.voice_sound = gun_voice;
    gun_count_reset();
    g->state = 13; g->flags = 0x2040000; g->speed = 0;
    player[0] = 0; player[1] = 60; player[2] = 150;
    heli_step(g); heli_step(g);
    assert(!(g->flags & 0x400000) && gun_loops == 0);
    reset();
}

/* An update with the player on the graph. */
static void tick_on(int count)
{
    gang_crowd_begin(&combat, groups, count, player);
    for (int i = 0; i < count; i++) {
        Gang *g = &groups[i];
        g->combat = &combat;
        gang_player_graph(g, NULL);
        gang_tick(g, &graphs, 0, player, 0, 0, 0, NULL, NULL);
    }
}

static void one_attacker_per_type(void)
{
    /* 073454: the squads of one type attack one at a time. A squad whose
       leader asked for the attack while another of its type holds the order
       gives its own up, and goes on doing so until the other is done.
       Squads of another type and retired squads do not count. */
    reset();
    Gang *first = squad(0, 0, 1), *second = squad(1, 0, 1), *agents = squad(2, 3, 1);
    /* The first squad's member lies on the ground with the order in hand. */
    first->flags = 2 | 8; first->fire_state = 3; first->fire_delay = 1;
    first->m[0].flags = 2; first->m[0].state = 6;
    second->flags = 2; second->fire_state = 1; second->state = 7;
    agents->flags = 2; agents->fire_state = 1;
    tick_on(3);
    assert((first->flags & 2) && first->fire_state == 3);
    assert(!(second->flags & 2) && second->fire_state == 1 && second->state == 7);
    assert((agents->flags & 2) && agents->fire_state == 2);
    /* 071bc8 and 071d00: its leader gives the chase up and comes round. */
    tick_on(3);
    assert(second->state == 8);
    tick_on(3);
    assert(second->state == 3);
    for (int i = 0; i < 5; i++) {
        second->flags |= 2;
        tick_on(3);
        assert((first->flags & 2) && !(second->flags & 2) && second->fire_state == 1);
    }
    /* The first squad is done: the next request stands. */
    first->flags = 0; first->fire_state = 0; first->m[0].flags = 0; first->m[0].state = 3;
    second->flags |= 2;
    tick_on(3);
    assert((second->flags & 2) && second->fire_state == 2);

    /* Two requests in one update: the squad that is updated first gives way. */
    reset();
    first = squad(0, 3, 1); second = squad(1, 3, 1);
    first->flags = second->flags = 2;
    first->fire_state = second->fire_state = 1;
    tick_on(2);
    assert(!(first->flags & 2) && first->fire_state == 1);
    assert((second->flags & 2) && second->fire_state == 2);

    /* A squad that is gone holds nobody up. */
    reset();
    first = squad(0, 3, 1); second = squad(1, 3, 1);
    first->flags = second->flags = 2;
    first->fire_state = 3; first->active = 0;
    second->fire_state = 1;
    tick_on(2);
    assert((second->flags & 2) && second->fire_state == 2);
}

static void follower_release(void)
{
    /* 073646: when the attack clock has sent the squad's last member, the
       squad that followed it is let go and makes for the player by itself. */
    reset();
    Gang *front = squad(0, 0, 2), *behind = squad(1, 0, 1);
    front->formation_next = behind; behind->formation_lead = front;
    front->flags = 2; front->fire_state = 2; front->fire_delay = 1;
    front->m[0].flags = front->m[1].flags = 0x40;
    tick_on(2);
    assert((front->m[0].flags & 2) && !(front->m[1].flags & 2) && front->fire_state == 2);
    assert(front->formation_next == behind && behind->formation_lead == front && !behind->target_player);
    int ticks = 0;
    while (!(front->m[1].flags & 2) && ticks < 400) {
        assert(front->fire_state == 2 && front->formation_next == behind && behind->formation_lead == front);
        tick_on(2);
        ticks++;
    }
    assert(ticks > 1 && ticks < 400);   /* the members go one after another */
    assert(front->fire_state == 3 && (front->flags & 8) && front->speed == 0);
    assert(!front->formation_next && !behind->formation_lead && behind->target_player);
}

static void order_body(void)
{
    /* 074a9c: with the order in hand a member registers his second body,
       which the spacing step passes over: he pushes nobody and nobody
       pushes him. A dog has the one body whatever it does. */
    case_kinds[0] = case_kinds[1] = 0;
    reset();
    Gang *a = squad(0, 0, 1), *b = squad(1, 0, 1);
    a->m[0].state = 6; a->m[0].flags = 2;
    b->m[0].pos[0] = 2;
    tick(2);
    position(&a->m[0], 0, 0, 0);
    position(&b->m[0], 2, 0, 0);
    /* The same pair once the order is over. */
    reset();
    a = squad(0, 0, 1); b = squad(1, 0, 1);
    a->m[0].state = 6;
    b->m[0].pos[0] = 2;
    tick(2);
    position(&a->m[0], -1, 0, 0);
    position(&b->m[0], 2.5f, 0, 0);
    /* Two members of one squad. */
    reset();
    a = squad(0, 0, 2);
    a->m[0].state = 6; a->m[0].flags = 2;
    a->m[1].pos[0] = 2;
    tick(1);
    position(&a->m[0], 0, 0, 0);
    position(&a->m[1], 2, 0, 0);
    case_kinds[0] = 2;
    reset();
    a = squad(0, 2, 1); b = squad(1, 0, 1);
    a->m[0].state = 8; a->m[0].flags = 2;
    b->m[0].pos[0] = 2;
    tick(2);
    position(&a->m[0], -1, 0, 0);
    position(&b->m[0], 2.5f, 0, 0);
}

int main(void)
{
    single_squad();
    separated_pair(0, 0);
    separated_pair(3, 3);
    separated_pair(0, 3);
    separated_pair(3, 0);
    separated_pair(0, 2);
    separated_pair(2, 4);
    separated_pair(9, 3);
    own_squad_first();
    {const int kinds[] = {0, 2, 3, 4, 6, 9, 25};
     for (unsigned k = 0; k < sizeof kinds / sizeof *kinds; k++) family_spacing(kinds[k]);}
    reused_squad_slot();
    approaching_squad();
    no_separation(0, 0, 0);
    no_separation(0, 1, 0);
    no_separation(4, 0, 0);
    no_separation(1, 4, 0);
    no_separation(3, 0, 3);
    no_separation(200, 0, 0);
    exclusions();
    registration();
    tackle();
    formation_spawn_height();
    terrain_strides();
    stride_facing();
    trooper_lowering();
    trooper_orders_pass_on();
    trooper_landing();
    trooper_burst_sound();
    offscreen_spawn();
    chief_rules();
    taban_rules();
    tank_rules();
    tank_body_rules();
    rocket_rules();
    heli_rules();
    one_attacker_per_type();
    follower_release();
    order_body();
    return 0;
}
