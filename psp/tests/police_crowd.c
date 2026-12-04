/* Exercise the production group update. Synthetic formation parameters leave
   the skaters' pursuers at rest so their spacing is directly observable. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/gang.h"

/* Clip lengths come from prepared data; a fixture writes its own. */
extern unsigned char PARA_FRAMES[30] __asm__("jgr_ptr_para_source_PARA_FRAMES");
/* The attack clock's table likewise; the numbers written here are the fixture's own. */
extern unsigned PARA_ATTACK[9] __asm__("jgr_ptr_para_source_PARA_ATTACK");

static Gang groups[4];
static GangCombat combat;
static Graphs graphs;
static float player[3];
static const float parameters[24] = {[9] = 3, [10] = 32, [12] = 16, [13] = 16};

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
        fprintf(stderr, "expected (%g, %g, %g), got (%g, %g, %g)\n",
                x, y, z, m->pos[0], m->pos[1], m->pos[2]);
    }
    assert(match);
}

static void separated_pair(int kind_a, int kind_b)
{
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

static void dog_squad_vertical_spacing(void)
{
    reset();
    Gang *dogs = squad(0, 2, 2);
    dogs->m[1].pos[1] = 2;
    tick(1);
    position(&dogs->m[0], 0, -1, 0);
    position(&dogs->m[1], 0, 2.5f, 0);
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
    Gang *dog = squad(3, 2, 1);
    dog->m[0].pos[0] = 3;
    tick(4);
    position(&officer->m[0], 0, 0, 0);
    position(&retired->m[0], 2, 0, 0);
    position(&dog->m[0], 3, 0, 0);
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

static int player_contact(void *context, const void *member, SourceActorContact *contact)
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

int main(void)
{
    single_squad();
    separated_pair(0, 0);
    separated_pair(3, 3);
    separated_pair(0, 3);
    separated_pair(3, 0);
    own_squad_first();
    dog_squad_vertical_spacing();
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
    offscreen_spawn();
    return 0;
}
