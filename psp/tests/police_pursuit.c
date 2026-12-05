/* Straight, unobstructed movement with synthetic tuning. */
#include <assert.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "../src/gang.h"
#include "source_data_mixed_police_member_inc__police_clip_frames_0.inc"
#include "source_data_police_clips.inc"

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

static void formation_side(int kind)
{
    /* 0713b0: 071260 turns every squad's table by the record's angle plus a
       half-turn, for the waiting places and for the slots under way. */
    static const float origin[3] = {10, 0, 20};
    static const float off[2][3] = {{8, 0, -10}, {-23, 0, -4}};
    for (int quarter = 0; quarter < 2; ++quarter) {
        float yaw = quarter ? 1.57079632679f : 0.f;
        gang_spawn(&squad, kind, kind, origin, yaw, 2, &graph, 4, NULL);
        squad.par = parameters;
        for (int i = 0; i < 2; ++i) memcpy(squad.m[i].off, off[i], 12);
        update(400, 0);
        for (int i = 0; i < 2; ++i) {
            const GangMember *m = &squad.m[i];
            float x = quarter ? origin[0] - off[i][2] : origin[0] - off[i][0];
            float z = quarter ? origin[2] + off[i][0] : origin[2] - off[i][2];
            assert(m->state == 1 && fabsf(m->pos[0] - x) < 1e-4f && fabsf(m->pos[2] - z) < 1e-4f);
            /* A waiting member faces the way the record says; a dog sets out
               on its beat a quarter-turn from it (094cf8). */
            if (kind == 2) assert(fabsf(m->yaw - (yaw + 1.57079632679f)) < 1e-3f);
            else assert(m->yaw == yaw);
        }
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

static void head_on(int kind)
{
    /* 072a08 and 1043bc: the squad's heading against the reverse of the
       player's velocity; a null velocity reads as an angle of zero. */
    static const struct {float v[3];int scattered;} cases[] = {
        {{0, 0, 0}, 1},            /* standing still */
        {{0, 0, -2}, 1},           /* coming straight at the squad */
        {{.9f, 0, -2}, 1},         /* 24 degrees off */
        {{1.3f, 0, -2}, 0},        /* 33 degrees off */
        {{0, 0, 2}, 0},            /* running away */
        {{0, -1, 0}, 0},           /* falling */
    };
    float tuning[24];
    memcpy(tuning, parameters, sizeof tuning);
    tuning[8] = 30; /* the attack range */
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; ++i) {
        reset_squad(&squad, kind, 0);
        squad.par = tuning;
        GangCombat combat = {0};
        memcpy(combat.velocity, cases[i].v, 12);
        squad.combat = &combat;
        squad.m[0].flags = 0x20;
        update(6, 0);
        assert(squad.state == 7 && (squad.flags & 2));
        assert(!(squad.flags & 0x800) == !cases[i].scattered);
    }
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

static int touching(void *context,const void *group,const void *member,SourceActorContact *hit)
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

/* Made-up clip lengths: clip n plays motion n. */
static void clip_lengths(int set)
{
    memset(POLICE_CLIP_FRAMES, 0, sizeof POLICE_CLIP_FRAMES);
    for (int i = 0; i < 20; ++i) clips[i] = set ? i : 0;
    if (!set) return;
    POLICE_CLIP_FRAMES[0] = 6;      /* waiting */
    POLICE_CLIP_FRAMES[1] = 8;      /* gait */
    POLICE_CLIP_FRAMES[6] = 3;      /* lying */
    POLICE_CLIP_FRAMES[7] = 4;      /* getting up */
    POLICE_CLIP_FRAMES[12] = 5;     /* on the ground after a hold */
    POLICE_CLIP_FRAMES[18] = 14;    /* thrown off, entered at frame 11 */
}

static int trodden_ticks;
static int trodden(void *context, const void *group, const void *member)
{
    (void)context; (void)group; (void)member;
    if (trodden_ticks <= 0) return 0;
    --trodden_ticks;
    return 1;
}

static void clip_clock(void)
{
    clip_lengths(1);
    GangMember *m = &squad.m[0];

    /* 0bdf30 ends a clip played once on the call that would pass its last
       frame, and 076530 prepares the clip its routine then asks for one
       tick later: thrown off for (14 - 11) + 1 ticks, on the ground for
       5 + 1. */
    reset_squad(&squad, 0, 0);
    m->state = 17; m->anim = 17; m->secondary_anim = 17;
    update(400, 0);
    assert(m->state == 17 && m->anim == 18 && m->frame == 11);
    update(400, 0);
    update(400, 0);
    assert(m->state == 17 && m->anim == 18 && m->frame == 13);
    update(400, 0);
    assert(m->state == 17 && m->anim == 12);
    update(400, 0);
    assert(m->state == 12 && m->anim == 12 && m->frame == 0);
    for (int i = 1; i <= 4; ++i) {
        update(400, 0);
        assert(m->state == 12 && m->anim == 12 && m->frame == i);
    }
    update(400, 0);
    assert(m->state == 12 && m->anim == 0);
    update(400, 0);
    assert(m->state == 3);

    /* 077e58: up after the clip's four frames. */
    reset_squad(&squad, 0, 0);
    m->state = 6; m->anim = 6; m->secondary_anim = 6; m->flags = 0x82000002u;
    update(400, 0);
    assert(m->state == 7 && m->anim == 7 && m->frame == 0);
    for (int i = 1; i <= 3; ++i) {
        update(400, 0);
        assert(m->state == 7 && m->frame == i && (m->flags & 0x3000000) == 0x1000000);
    }
    update(400, 0);
    assert(m->state == 8 && m->anim == 1 && !(m->flags & 0x3000000));

    /* 07552c: he stays down, in the lying clip, while the player is on him.
       Let go in the middle of that clip he gets up through the whole clip;
       let go on its last frame he is up at once, the frame test being made
       on the clip in hand. */
    for (int hold = 2; hold <= 3; ++hold) {
        GangCombat combat = {.police_trodden = trodden};
        reset_squad(&squad, 0, 0);
        squad.combat = &combat;
        m->state = 6; m->anim = 6; m->secondary_anim = 6; m->flags = 0x82000002u;
        update(400, 0);
        assert(m->state == 7 && m->anim == 7);
        trodden_ticks = hold;
        for (int i = 0; i < hold; ++i) {
            update(400, 0);
            assert(m->state == 7 && m->anim == 6 && m->frame == i && (m->flags & 0x2000000));
        }
        update(400, 0);
        if (hold == 3) assert(m->state == 8 && m->anim == 1);
        else {
            assert(m->state == 7 && m->anim == 7 && m->frame == 0 && (m->flags & 0x3000000) == 0x1000000);
            for (int i = 1; i <= 3; ++i) { update(400, 0); assert(m->state == 7 && m->frame == i); }
            update(400, 0);
            assert(m->state == 8 && m->anim == 1);
        }
        /* One who is called off is not held. */
        reset_squad(&squad, 0, 0);
        squad.combat = &combat;
        m->state = 7; m->anim = 7; m->secondary_anim = 7; m->flags = 0x81000012u;
        trodden_ticks = 9;
        update(400, 0);
        assert(m->anim == 7 && trodden_ticks == 9);
        squad.combat = NULL;
    }

    /* 076764: the waiting pose holds while its blend runs out, then the clip
       repeats with its full length. */
    reset_squad(&squad, 0, 0);
    squad.state = 7; squad.flags = 2; squad.speed = 0;
    m->anim = 0; m->secondary_anim = -1;
    update(2, 0);
    assert(m->state == 3 && m->anim == 0 && m->frame == 0 && m->police.blend == .8f);
    int held = 0;
    while (m->police.blend > 0) { update(2, 0); assert(m->frame == 0); ++held; }
    assert(held == 5);
    for (int i = 1; i <= 5; ++i) { update(2, 0); assert(m->anim == 0 && m->frame == i); }
    update(2, 0);
    assert(m->frame == 0);

    /* The gait begins on a step that moved the member on both axes: one
       along a single axis leaves the waiting clip running. */
    reset_squad(&squad, 0, 0);
    m->anim = 0; m->secondary_anim = 0;
    for (int i = 0; i < 9; ++i) update(400, 0);
    assert(m->speed == 2 && m->pos[2] > 0 && m->pos[0] == 0 && m->anim == 0);
    float beat[3] = {300, 0, 400};
    gang_tick(&squad, &world, 0, beat, 0, 0, 0, NULL, NULL);
    assert(m->pos[0] != 0 && m->anim == 1);
    gang_tick(&squad, &world, 0, beat, 0, 0, 0, NULL, NULL);
    assert(m->frame == 1 && m->police.gait == 0 && m->police.blend == .8f);
    /* 0768e8: seven tenths of a frame a tick while the blend runs out, then
       the gait follows the speed by a tenth a tick. */
    gang_tick(&squad, &world, 0, beat, 0, 0, 0, NULL, NULL);
    assert(fabsf(m->frame - 1.7f) < .0001f && m->police.gait == 0);
    for (int i = 0; i < 4; ++i) gang_tick(&squad, &world, 0, beat, 0, 0, 0, NULL, NULL);
    assert(m->police.blend == 0 && m->police.gait == 0);
    float before = m->frame;
    gang_tick(&squad, &world, 0, beat, 0, 0, 0, NULL, NULL);
    assert(fabsf(m->police.gait - .1f) < .0001f && fabsf(m->frame - before - .73f) < .0001f);
    /* It ends with the speed. */
    squad.state = 7; squad.flags = 2; squad.speed = 0;
    int ticks = 0;
    float rest[3] = {squad.pos[0], 0, squad.pos[2] + 2};
    while (m->anim == 1 && ticks++ < 60) {
        assert(m->speed != 0);
        gang_tick(&squad, &world, 0, rest, 0, 0, 0, NULL, NULL);
    }
    assert(m->anim == 0 && m->speed == 0);
    clip_lengths(0);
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

/* A level floor at Y=0 for a member's stride: the segment ends a unit below
   the feet, or at the feet of a member who holds the order. */
static void level_floor(void *context, const float *from, const float *to, unsigned flags, RivalTerrain *result)
{
    (void)context;
    float top = from[1] + 3.f, bottom = to[1] - ((flags & 2) ? 0.f : 1.f);
    *result = (RivalTerrain){0};
    if (top < 0.f || bottom > 0.f) return;
    float t = top / (top - bottom);
    result->hit = result->floor = 1;
    result->point[0] = from[0] + t * (to[0] - from[0]);
    result->point[2] = from[2] + t * (to[2] - from[2]);
}

static void marching(int kind, GangCombat *combat, float *tuning)
{
    memcpy(tuning, parameters, sizeof parameters);
    tuning[17] = .25f; tuning[18] = 2;
    reset_squad(&squad, kind, 0);
    squad.par = tuning;
    squad.combat = combat;
    squad.m[0].flags = 0x20;            /* only the leader probes */
    squad.speed = 2;                    /* the squad's top speed */
    if (kind == 6) squad.state = 4;     /* Kairiki's own leader: its direct approach */
}

static void other_leaders_stride(int kind)
{
    /* 07283c for 071260's other squads (the Kidoutai and both flame troops)
       and 08c68c / 08c8a8 for Kairiki's own leader: the step is probed from
       3 above the squad's place to 1 below the new one and taken up to the
       floor it meets. On a level floor that is three quarters of the speed. */
    float tuning[24];
    RouteScene scene = {.floor = 1};
    GangCombat combat = {.context = &scene, .police_terrain = route_probe};
    marching(kind, &combat, tuning);
    update(400, 0);
    assert(scene.probes == 1 && squad.pos[2] == 0);
    for (int i = 1; i <= 6; ++i) {
        update(400, 0);
        assert(scene.probes == i + 1 && squad.pos[2] == 1.5f * i && squad.speed == 2);
    }
}

static void held_step(void)
{
    /* 072618 passes over a squad that has no speed, and 07283c then leaves
       the leader's own place where its last step put it. The attack clock
       stops a squad after its leader has queued a stride: that stride is
       never taken, and the first one after the attack covers three quarters
       of the lead that was left over and of the new step together. */
    float tuning[24];
    RouteScene scene = {.floor = 1};
    GangCombat combat = {.context = &scene, .police_terrain = route_probe};
    marching(0, &combat, tuning);
    for (int i = 0; i < 4; ++i) update(400, 0);
    assert(squad.pos[2] == 4.5f && squad.route_stride.flags);
    /* The order is out and the squad stands; a member lies on the ground
       with the order in hand. */
    GangMember *m = &squad.m[0];
    squad.state = 7; squad.flags |= 2 | 8; squad.speed = 0;
    squad.fire_state = 3; squad.fire_delay = 1;
    m->flags = 2; m->state = 6;
    for (int i = 0; i < 5; ++i) {
        update(400, 0);
        assert(squad.pos[2] == 4.5f && squad.speed == 0);
        assert(squad.route_stride.held && !squad.route_stride.flags && squad.route_stride.goal[2] == 6.5f);
    }
    /* The attack is over. The squad sets out from the place it kept: a
       quarter unit of speed takes it 0.75 x (2 + 0.25). */
    squad.state = 5; squad.flags = 0; squad.fire_state = 0;
    m->flags = 0x20;
    update(400, 0);
    assert(squad.pos[2] == 4.5f && squad.speed == .25f && !squad.route_stride.held);
    update(400, 0);
    assert(fabsf(squad.pos[2] - 6.1875f) < 1e-4f && squad.speed == .5f);
    update(400, 0);
    assert(fabsf(squad.pos[2] - 6.5625f) < 1e-4f);
}

static void flame_volleys(int kind)
{
    /* 073e60 sets flag 8 of the record when a volley is called, and 0740e8
       ends the volley by clearing the order alone. 071bc8 walks a chasing
       squad up only while that flag is clear: the squad closes in while it
       waits for its first volley and stands through every later attack. */
    GangCombat combat = {0};
    reset_squad(&squad, kind, 0);
    squad.combat = &combat;
    squad.state = 7; squad.flags = 2; squad.speed = 2;
    GangMember *m = &squad.m[0];
    m->flags = 0x40;
    update(400, 0);
    float walked = squad.pos[2];
    assert(walked > 0 && !(squad.flags & 8));
    update(400, 0);                     /* the volley is called after the leader's step */
    assert(squad.pos[2] > walked && (squad.flags & 8));
    float stood = squad.pos[2];
    int ticks = 0;
    for (; squad.fire_state != 4 && ticks < 100; ++ticks) {
        update(400, 0);
        assert(squad.pos[2] == stood && squad.state == 7);
    }
    assert(squad.fire_state == 4 && ticks >= 15);
    m->flags &= ~2u;                    /* the member has fired */
    update(400, 0);
    assert(!(squad.flags & 0x80000002u) && (squad.flags & 8) && squad.pos[2] == stood);
    update(400, 0);
    assert(squad.fire_state == 0 && (squad.flags & 8) && squad.state == 8);
    /* The next attack: the leader does not take a step. */
    squad.state = 7; squad.flags |= 2; squad.speed = 2;
    m->flags = 0x40;
    for (int i = 0; i < 20; ++i) {
        update(400, 0);
        assert(squad.pos[2] == stood && squad.state == 7);
    }
    assert(m->flags & 2);               /* and the volley went out */
}

static void climbing_squad(int kind, GangCombat *combat, const GGraph *way, const float *tuning)
{
    const float origin[3] = {0, 0, 10};
    gang_spawn(&squad, kind, kind, origin, 0, 1, way, 4, NULL);
    squad.par = tuning; squad.combat = combat;
    squad.flags = 0; squad.node = 0; squad.target_player = 1;
    squad.state = kind == 6 ? 2 : 3; squad.log_state = squad.state;
    squad.m[0].flags = 0x20;
}

static void kairiki_climb(void)
{
    /* 08c278, Kairiki's own follow, keeps the height of the route point in:
       the points of a route lie above the floor, so his heading pitches up
       to them (06da4c turns pitch and yaw by the same allowance), the step
       along the floor is shorter by the cosine and his own place rises by
       the sine. 071260's squads head for the point on the level. */
    static GNode way[2];
    static int way_links[2] = {1, 0};
    static float way_portals[2][3] = {{0, 20, 100}, {0, 20, 100}};
    way[0] = (GNode){.min = {-50, -10, 0}, .max = {50, 90, 100}, .pos = {0, 20, 50}, .nlinks = 1, .link0 = 0};
    way[1] = (GNode){.min = {-50, -10, 100}, .max = {50, 90, 200}, .pos = {0, 20, 150}, .nlinks = 1, .link0 = 1};
    GGraph route = {.n = 2, .nodes = way};
    Graphs ways = {.nlinks = 2, .link = way_links, .lpos = &way_portals[0][0]};
    float tuning[24];
    memcpy(tuning, parameters, sizeof tuning);
    tuning[2] = 1000; tuning[17] = .25f; tuning[18] = 2; tuning[21] = 1024;
    const float beat[3] = {0, 0, 190};
    const float bam = 6.28318530718f / 65536.f;
    for (int kind = 6; kind >= 0; kind -= 6) {
        climbing_squad(kind, NULL, &route, tuning);
        int steps = 0;
        for (int i = 0; i < 12; ++i) {
            float before[3], speed = squad.speed;
            int pitch = squad.route_stride.pitch;
            memcpy(before, squad.pos, 12);
            gang_tick(&squad, &ways, 0, beat, 0, 0, 0, NULL, NULL);
            assert(squad.state == (kind == 6 ? 3 : 4));
            assert(squad.pos[0] == 0);
            float along = squad.pos[2] - before[2], up = squad.pos[1] - before[1];
            if (kind != 6) {
                assert(squad.route_stride.pitch == 0 && up == 0 && fabsf(along - speed) < 1e-4f);
                continue;
            }
            if (i == 0) {assert(squad.route_stride.pitch == 0 && along == 0); continue;}
            int turned = squad.route_stride.pitch - pitch;
            assert(turned >= 0 && turned <= 1024);
            if (i <= 2) assert(turned == 1024);     /* the point is still more than two turns up */
            assert(fabsf(along - speed * cosf(squad.route_stride.pitch * bam)) < 1e-3f);
            assert(fabsf(up - speed * sinf(squad.route_stride.pitch * bam)) < 1e-3f);
            if (speed > 0) {assert(up > 0 && along < speed); steps++;}
        }
        assert(kind != 6 || (steps >= 8 && squad.pos[1] > 1));
    }

    /* 08c68c: a stride that found a floor levels the pitch by the same
       allowance (06da4c, on the same call that turns the heading); a stride
       into the air zeroes it. The follow then turns it up again. */
    for (int floor = 1; floor >= 0; --floor) {
        RouteScene scene = {.floor = floor};
        GangCombat combat = {.context = &scene, .police_terrain = route_probe};
        climbing_squad(6, &combat, &route, tuning);
        squad.speed = 2;
        for (int i = 0; i < 3; ++i) gang_tick(&squad, &ways, 0, beat, 0, 0, 0, NULL, NULL);
        assert(squad.state == 3 && squad.route_stride.flags);
        assert(squad.route_stride.next[2] - squad.pos[2] >= .1f);
        squad.route_stride.pitch = 8192;
        gang_tick(&squad, &ways, 0, beat, 0, 0, 0, NULL, NULL);
        assert(squad.route_stride.pitch == (floor ? 8192 - 2 * 1024 : 1024));
    }
}

static void leap_pitch(int kind)
{
    /* 0755b8: the launch turns the member toward level by at most 0x2aaa
       (0x71c in the scattered attack), and 075328 steps along his own
       forward, pitch included: a leap that starts on the step up a kerb
       covers less ground. The landing levels him. */
    const float bam = 6.28318530718f / 65536.f;
    for (int head_on = 0; head_on <= 1; ++head_on) {
        reset_squad(&squad, kind, 0);
        int draws = 0;
        GangCombat combat = {.context = &draws, .random15 = midpoint_random};
        squad.combat = &combat;
        squad.state = 2;
        squad.flags = head_on ? 0x800 : 0;
        GangMember *m = &squad.m[0];
        m->state = 4;
        if (kind == 23) m->police.flames.ready = 1;
        m->police.recoil[2] = 20;
        m->police.pitch = 0x2aaa + 0x2000;
        update(400, 0);
        int pitch = head_on ? 0x2aaa + 0x2000 - 0x71c : 0x2000;
        float speed = head_on ? 5.f : 3.f;
        assert(m->state == 5 && m->police.pitch == pitch && m->speed == speed);
        assert(m->pos[0] == 0 && fabsf(m->pos[2] - speed * cosf(pitch * bam)) < 1e-3f);
        if (head_on) continue;
        /* 0749c4: the body a state routine's contacts were found with stood
           where the member was one update before. */
        float launched[3];
        memcpy(launched, m->pos, 12);
        assert(m->police.body[2] == 0);
        m->police.grounded = 1;
        update(400, 0);
        assert(m->state == 6 && m->police.pitch == 0);
        assert(m->police.body[2] == 0 && m->pos[2] == launched[2]);
        update(400, 0);
        assert(m->police.body[2] == launched[2]);
    }
}

static void recovery_return(int kind)
{
    /* 071b66 looks up the published place, which the step of this update
       has not moved yet: a squad is back on the graph one update after it
       crossed into a node. */
    reset_squad(&squad, kind, 0);
    squad.state = 6; squad.target_player = 0; squad.speed = 2;
    squad.pos[0] = 1001.5f;             /* the node ends at 1000 */
    squad.dir[0] = -1; squad.dir[2] = 0;
    squad.m[0].flags = 0x20;
    update(0, 0);
    assert(squad.state == 6 && squad.pos[0] < 1000 && squad.pos[0] > 999);
    update(0, 0);
    assert(squad.state == 3 && squad.target_player == 1);
}

static void knock_back(void)
{
    /* 078020..0783ec: while the push lasts a member slides along it and
       turns to it by 0x38e an update: his face when he was struck from
       behind (10, 11), his back when from the front (13, 14). Every step is
       a stride. The update that finds the clip over drops its step.
       078238, 07850c: once he is up, a member who was waiting goes back to
       it and one whose squad regroups joins that. */
    clip_lengths(1);
    POLICE_CLIP_FRAMES[10] = 6; POLICE_CLIP_FRAMES[13] = 6;
    POLICE_CLIP_FRAMES[15] = 5;
    GangCombat combat = {.police_terrain = level_floor};
    for (int outcome = 0; outcome < 3; ++outcome) for (int front = 0; front <= 1; ++front) {
        reset_squad(&squad, 0, 0);
        squad.combat = &combat; squad.state = 1;
        squad.flags = outcome == 1 ? 1 : outcome == 2 ? 0x10000 : 0;
        GangMember *m = &squad.m[0];
        m->state = m->anim = m->secondary_anim = front ? 13 : 10;
        m->flags = 0x1000000 | (outcome == 1);
        m->speed = 1;
        m->police.recoil[0] = 1;        /* pushed along +x while facing +z */
        float drop = 0, slid = 0;
        for (int i = 1; i <= 7; ++i) {
            float speed = m->speed;
            update(400, 0);
            int facing = (int)lrintf(m->visual_yaw * (65536.f / 6.28318530718f)) & 65535;
            assert(facing == ((front ? -910 : 910) * i & 65535) && m->yaw == m->visual_yaw);
            /* The stride of the update before has just been published. */
            assert(fabsf(m->pos[0] - .75f * slid) < 1e-4f && m->pos[2] == 0);
            if (i == 7) break;
            if (i == 1) drop = speed - m->speed;
            assert(m->state == (front ? 13 : 10) && drop > 0 && fabsf(speed - m->speed - drop) < 1e-6f);
            slid += speed;
        }
        /* Six frames of the clip, and the update after them: the member lies
           where his sixth stride put him, and the seventh is not taken. */
        assert(m->state == (front ? 15 : 12) && m->speed == 0);
        for (int i = 8; i <= 12; ++i) {
            update(400, 0);
            assert(fabsf(m->pos[0] - .75f * slid) < 1e-4f && m->state == (front ? 15 : 12));
        }
        assert(m->anim == 0 && (m->flags & 0x1000000));
        update(400, 0);
        assert(!(m->flags & 0x1000000) && m->speed == 0);
        if (outcome == 1) assert(m->state == 1 && m->anim == 8);
        else if (outcome == 2) assert(m->state == 9 && m->anim == 2);
        else assert(m->state == 3);
    }
    clip_lengths(0);
}

static void dog_beat(void)
{
    /* 094cf8 / 09521c: a waiting dog walks between two points 20 to either
       side of its place along the owner's X axis, steering by 0x444 an
       update and turning round when it is within the squad's twelfth
       number of the point. 094ba8 ends in 0749c4: each step is a stride. */
    const float origin[3] = {0, 0, 0};
    float tuning[24];
    memcpy(tuning, parameters, sizeof tuning);
    tuning[17] = .25f; tuning[18] = 2;
    GangCombat combat = {.police_terrain = level_floor};
    float stride[2] = {0, 0};
    for (int floor = 0; floor <= 1; ++floor) {
        gang_spawn(&squad, 2, 2, origin, 0, 1, &graph, 4, NULL);
        squad.par = tuning;
        squad.combat = floor ? &combat : NULL;
        GangMember *m = &squad.m[0];
        update(400, 0);
        assert(m->state == 1 && (m->flags & 1));
        float low = 0, high = 0, wide = 0, before[3];
        int heading = 0, have = 0, turns = 0, side = 0;
        for (int i = 0; i < 900; ++i) {
            memcpy(before, m->pos, 12);
            update(400, 0);
            assert(m->state == 1);
            float dx = m->pos[0] - before[0], dz = m->pos[2] - before[2], step = sqrtf(dx * dx + dz * dz);
            if (step == 0) continue;    /* the first stride is still to come */
            if (stride[floor] == 0) stride[floor] = step;
            assert(fabsf(step - stride[floor]) < 1e-3f);
            int now = (int)lrintf(atan2f(dx, dz) * (65536.f / 6.28318530718f));
            if (have) assert(abs((short)(now - heading)) <= 0x444 + 2);
            heading = now; have = 1;
            if (m->pos[0] < low) low = m->pos[0];
            if (m->pos[0] > high) high = m->pos[0];
            if (fabsf(m->pos[2]) > wide) wide = fabsf(m->pos[2]);
            int now_side = m->pos[0] > 10 ? 1 : m->pos[0] < -10 ? -1 : side;
            if (now_side != side) {turns++; side = now_side;}
        }
        /* It turns round within the given distance of a point and comes
           about on the circle its steering allows, so it runs past the
           point by no more than that and swings two radii wide. */
        float radius = stride[floor] / (0x444 * (6.28318530718f / 65536.f));
        assert(high > 20 - tuning[12] && high < 20 + tuning[12] + radius + .1f);
        assert(low < tuning[12] - 20 && low > -20 - tuning[12] - radius - .1f);
        assert(wide > radius && wide < 2 * radius + .1f);
        assert(turns >= 3);
    }
    assert(fabsf(stride[1] - .75f * stride[0]) < 1e-3f);
}

int main(void)
{
    const int families[] = {0, 3, 5, 23};
    formation_side(2);
    for (unsigned i = 0; i < sizeof families / sizeof *families; ++i) {
        group_approach(families[i]);
        member_pursuit(families[i]);
        leader_terrain(families[i]);
        attack_jump(families[i], 0);
        attack_jump(families[i], 1);
        dive_landing(families[i]);
        formation_side(families[i]);
        head_on(families[i]);
    }
    linked_agents();
    compact_linked_squads();
    clip_clock();
    {const int others[] = {4, 6, 9, 25};
     for (unsigned i = 0; i < sizeof others / sizeof *others; ++i) other_leaders_stride(others[i]);}
    held_step();
    flame_volleys(9);
    flame_volleys(25);
    kairiki_climb();
    for (unsigned i = 0; i < sizeof families / sizeof *families; ++i) {
        leap_pitch(families[i]);
        recovery_return(families[i]);
    }
    recovery_return(4);
    recovery_return(9);
    knock_back();
    dog_beat();
    return 0;
}
