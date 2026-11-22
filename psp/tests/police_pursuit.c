/* Straight, unobstructed movement with synthetic tuning. */
#include <assert.h>
#include <math.h>
#include <string.h>
#include "../src/gang.h"

static GNode node = {.min = {-1000,-100,-1000}, .max = {1000,100,1000}};
static GGraph graph = {.n = 1, .nodes = &node};
static Graphs world;
static Gang squad, lead;
static const float parameters[24] = {
    [0] = 1000, [3] = 2, [4] = 3, [5] = .5f, [6] = .25f, [7] = .125f,
    [9] = 1, [10] = 8, [11] = 20, [12] = 3, [13] = 5,
    [19] = 12, [20] = 4, [21] = 8192, [22] = 512
};

float player_fsca_sin(int angle)
{
    return sinf((angle & 65535) * (6.28318530718f / 65536.f));
}

static void reset_squad(Gang *g, int kind, float z)
{
    const float origin[3] = {0, 0, z};
    gang_spawn(g, kind, kind, origin, 0, 1, &graph, 4, NULL);
    g->par = parameters;
    g->flags = 0;
    g->state = 5;
    g->log_state = 5;
    g->node = 0;
    g->target_player = 1;
    g->route_brake = parameters[12];
    g->m[0].state = 3;
    g->m[0].flags = 0;
    g->m[0].police.grounded = 1;
}

static void update(float beat_z, float beat_speed)
{
    float beat[3] = {0, 0, beat_z};
    gang_tick(&squad, &world, 0, beat, beat_speed, 0, 0, NULL, NULL);
}

static void group_approach(int kind)
{
    reset_squad(&squad, kind, 0);
    for (int i = 0; i < 20; ++i) update(400, 0);
    assert(squad.speed == 2);

    /* Two units from a stationary player, the formation comes to rest. */
    reset_squad(&squad, kind, 0);
    squad.state = 7;
    squad.flags = 2;
    squad.speed = 3;
    update(2, 0);
    assert(squad.speed == 0 && squad.pos[2] == 0);

    /* Beat's own speed doesn't extend the twenty-unit braking range. */
    reset_squad(&squad, kind, 0);
    squad.state = 7;
    squad.flags = 2;
    squad.speed = 3;
    update(20.5f, 1);
    assert(squad.speed == 3 && squad.pos[2] == 3);
}

static void member_pursuit(int kind)
{
    reset_squad(&squad, kind, 0);
    GangMember *m = &squad.m[0];
    m->pos[2] = -300;
    m->speed = parameters[3] + parameters[5];
    /* Hold the leader still while the member catches its formation slot. */
    for (int i = 0; i < 10; ++i) {
        squad.state = 2;
        update(400, 0);
        assert(m->speed == 2.5f);
    }
    assert(m->pos[2] == -275);
    m->speed = 0;
    m->flags |= 0x10;
    for (int i = 1; i <= 6; ++i) {
        squad.state = 2;
        update(400, 0);
        assert(m->speed == (i < 4 ? i : 4));
    }
}

static void linked_agents(void)
{
    reset_squad(&lead, 3, 500);
    reset_squad(&squad, 3, 0);
    squad.formation_lead = &lead;
    lead.formation_next = &squad;
    update(600, 0);
    assert(squad.speed == .5f);
    for (int i = 0; i < 15; ++i) update(600, 0);
    assert(squad.speed == 2.5f);
    squad.flags |= 0x40;
    lead.speed = 1.25f;
    update(600, 0);
    assert(squad.speed == lead.speed);
}

typedef struct { int probes, floor, wall; } RouteScene;

static void route_probe(void *context,const float *from,const float *to,unsigned flags,RivalTerrain *result)
{
    RouteScene *scene=context;
    scene->probes++;
    assert(flags==0); /* A leader's segment ends one unit below its proposed feet even in state 7. */
    *result=(RivalTerrain){0};
    if(!scene->floor)return;
    float t=(from[1]+3.f)/(from[1]+3.f-(to[1]-1.f));
    result->hit=result->floor=1;
    result->point[0]=from[0]+t*(to[0]-from[0]);
    result->point[2]=from[2]+t*(to[2]-from[2]);
    if(scene->wall && from[2]<=1.25f && result->point[2]>1.25f) {
        result->point[2]=1.25f;
        result->wall=1;
        result->normal[2]=-1.f;
    }
}

static void leader_terrain(int kind)
{
    float tuning[24];memcpy(tuning,parameters,sizeof tuning);
    tuning[17]=.25f;tuning[18]=2;
    RouteScene scene={.floor=1};
    GangCombat combat={.context=&scene,.police_terrain=route_probe};
    reset_squad(&squad,kind,0);
    squad.par=tuning;
    squad.m[0].flags=0x20; /* Count only the route leader's probes. */
    squad.combat=&combat;
    squad.state=7;squad.flags=2;squad.speed=3;
    update(400,0);
    assert(scene.probes==1 && squad.pos[2]==0);
    update(400,0);
    assert(scene.probes==2 && squad.pos[2]==2.25f && squad.speed==3);

    reset_squad(&squad,kind,0);
    squad.par=tuning;squad.combat=&combat;squad.m[0].flags=0x20;
    scene.wall=1;squad.speed=2;
    update(400,0);update(400,0);
    assert(squad.pos[2]==.25f && (squad.flags&0x200));
    update(400,0);
    assert(fabsf(squad.pos[0])>.1f); /* the next move turns along the wall */

    reset_squad(&squad,kind,0);
    squad.par=tuning;squad.combat=&combat;squad.m[0].flags=0x20;
    scene.floor=0;squad.speed=2;
    update(400,0);update(400,0);
    assert(squad.pos[2]==2 && squad.vy==-.25f && (squad.flags&0x80));
    update(400,0);
    assert(squad.pos[1]==-.25f && squad.vy==-.5f);

    reset_squad(&squad,kind,0);
    squad.combat=&combat;squad.m[0].flags=0x20;
    scene.probes=0;squad.state=1;
    update(400,0);
    assert(scene.probes==0);
}

static unsigned midpoint_random(void *context)
{
    ++*(int *)context;
    return 16384;
}

static void attack_jump(int kind, int head_on)
{
    reset_squad(&squad, kind, 0);
    int draws = 0;
    GangCombat combat = {.context = &draws, .random15 = midpoint_random};
    squad.combat = &combat;
    squad.state = 2;
    squad.flags = head_on ? 0x800 : 0;
    GangMember *m = &squad.m[0];
    m->state = 4;
    /* Start with the hand effect initialized so only the lunge draws RNG. */
    if (kind == 23) m->police.flames.ready = 1;
    m->police.recoil[0] = 20;
    m->police.vy = .25f;
    update(400, 0);
    assert(m->state == 5 && m->speed == (head_on ? 5.f : 3.f));
    assert(draws == (head_on ? 2 : 0));
    assert(m->yaw > 0 && fabsf(m->yaw - (head_on ? .1745f : 1.0471f)) < .001f);
    assert(m->pos[1] == .25f);
}

typedef struct {int touches,blasts,wall;float blast_z;} DiveScene;

static int touching(void *context,const void *member,SourceActorContact *hit)
{
    (void)member;(void)hit;
    ((DiveScene *)context)->touches++;
    return 1;
}

static void blast(void *context,const float *position,int variant)
{
    DiveScene *scene=context;
    assert(variant==0);
    scene->blasts++;
    scene->blast_z=position[2];
}

static void dive_wall(void *context,const float *from,const float *to,unsigned flags,RivalTerrain *hit)
{
    (void)from;
    DiveScene *scene=context;
    *hit=(RivalTerrain){0};
    if(!(flags&2) || !scene->wall)return;
    scene->wall=0;
    hit->hit=hit->wall=1;
    hit->point[2]=to[2]*.5f;
    hit->normal[2]=-1;
}

static void dive_landing(int kind)
{
    DiveScene scene={0};PoliceGrips grips={0};
    GangCombat combat={.context=&scene,.grips=&grips,.grip_eligible=1,
                       .police_contact=touching,.explosion=blast};
    reset_squad(&squad,kind,0);
    squad.combat=&combat;squad.state=2;
    GangMember *m=&squad.m[0];
    m->state=4;m->flags=2;m->police.recoil[2]=30;
    update(400,0);
    assert(m->state==5 && scene.touches==0 && m->pos[2]==3);
    update(400,0);
    if(kind==5) {
        assert(m->state==5 && scene.touches==1 && !scene.blasts);
        m->police.grounded=1;
        update(400,0);
        assert(m->state==19 && scene.touches==1 && scene.blasts==1 && scene.blast_z==6);
    } else {
        assert(m->state==16 && m->pos[2]==3 && police_grip_count(&grips)==1);
        update(400,0);
        assert(m->state==18 && police_grip_count(&grips)==0);
    }

    /* Landing without contact uses the current feet. A further three-unit
       step would put the near miss inside the blast radius. */
    combat.police_contact=NULL;
    const float distances[]={15.f,15.125f};
    for(unsigned i=0;i<2;i++) {
        reset_squad(&squad,kind,0);squad.combat=&combat;squad.state=2;
        m=&squad.m[0];m->state=5;m->flags=2;m->speed=3;
        scene.blasts=0;
        update(distances[i],0);
        int detonates=kind==5 && i==0;
        assert(m->state==(detonates?19:6) && scene.blasts==detonates);
        assert(m->pos[2]==0 && (!detonates || scene.blast_z==0));
    }

    /* The first collision fixes XZ at the intersection plus its normal.
       Flight applies the original three-unit push on the following tick. */
    reset_squad(&squad,kind,0);squad.combat=&combat;squad.state=2;
    combat.police_terrain=dive_wall;scene.wall=1;
    m=&squad.m[0];m->state=4;m->flags=2;m->police.recoil[2]=30;
    update(400,0);
    assert(m->pos[2]==0 && (m->flags&0x200));
    update(400,0);
    assert(m->pos[2]==.5f && m->speed==0);
    update(400,0);
    assert(m->pos[2]==-2.5f);
}

static void compact_linked_squads(void)
{
    static Gang slots[4];
    reset_squad(&slots[1], 3, 100);
    reset_squad(&slots[3], 3, 0);
    slots[1].formation_next = &slots[3];
    slots[3].formation_lead = &slots[1];
    assert(gang_compact(slots, 4) == 2);
    assert(slots[0].formation_next == &slots[1]);
    assert(slots[1].formation_lead == &slots[0]);
    assert(slots[0].pos[2] == 100 && slots[1].pos[2] == 0);

    reset_squad(&slots[2], 3, -100);
    slots[1].active = 0;
    slots[1].formation_next = &slots[2];
    slots[2].formation_lead = &slots[1];
    slots[2].target_player = 0;
    assert(gang_compact(slots, 3) == 2);
    assert(!slots[0].formation_next && !slots[1].formation_lead);
    assert(slots[1].target_player && slots[1].pos[2] == -100);
}

int main(void)
{
    const int families[] = {0, 3, 5, 23};
    for (unsigned i = 0; i < sizeof families / sizeof *families; ++i) {
        group_approach(families[i]);
        member_pursuit(families[i]);
        leader_terrain(families[i]);
        attack_jump(families[i], 0);
        attack_jump(families[i], 1);
        dive_landing(families[i]);
    }
    linked_agents();
    compact_linked_squads();
    return 0;
}
