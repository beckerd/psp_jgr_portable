#ifndef GANG_H
#define GANG_H
#include "object_graffiti.h"
#include "npc_visibility.h"
#include "helidestruct.h"
#include "enemy_gun.h"
#include "police_grab.h"
#include "source_body.h"
#include "taban_attack.h"
#include "enemy_flame.h"
#include "sniper_ai.h"
/* 0e00a8 / 0e01d0: previous ray's first contact and subsequent floor. */
typedef struct {int hit,wall,floor;float point[3],normal[3],height;} RivalTerrain;
struct GLaunchList;
typedef struct GangCombat {
    void *context;
    unsigned (*shot)(void *,const float *,const float *,int,int);
    int (*shot_result)(void *,unsigned);
    void (*sound)(void *,int,const float *);
    void (*missile)(void *,const float *,const float *,int);
    int (*anchor)(void *,const void *,int,float *);
    int (*taban_anchor)(void *,const void *,float [2][3]);
    void (*taban_sound)(void *,const float *);
    void (*mine_sound)(void *,const float *);
    int (*mine_chain)(void *,const float *);
    void (*explosion)(void *,const float *,int);
    unsigned (*gun_sound)(void *,unsigned,int,const float *);
    unsigned (*voice_sound)(void *,unsigned,int,const float *);
    unsigned (*fire_stream)(void *,const void *,void *,int,int);
    void (*strong_attack)(void *,const void *,const void *);
    void (*burning_hands)(void *,const void *,const void *);
    unsigned (*random15)(void *);
    void (*gas)(void *,const float *,int);
    void (*shell)(void *,const void *,const void *);
    void (*tank_shell)(void *,const float *,float,float,int);
    int (*contact)(void *,const float *,const float *,float,int);
    void (*electric)(void *,const void *);
    PoliceGrips *grips;
    int grip_eligible,grip_anchors_valid,pursuit_blocked;float grip_anchors[3][3];
    int (*police_contact)(void *,const void *group,const void *member,SourceActorContact *);
    /* 07552c: the player's contact body is on the panel of a downed member. */
    int (*police_trodden)(void *,const void *,const void *);
    int (*sniper_contact)(void *,const void *);
    int (*beam_contact)(void *,const float *,const float *,float);
    int (*rival_contact)(void *,const void *,const float previous[3]);
    void (*rival_terrain)(void *,const float *,const float *,RivalTerrain *);
    void (*police_terrain)(void *,const float *,const float *,unsigned,RivalTerrain *);
    /* 07f4f8 / 082eb8 / 0ac800 -> 0b648c: a route vehicle's own segment,
       level mask 3. */
    void (*patcar_terrain)(void *,const float *,const float *,RivalTerrain *);
    /* 0b6f24: the moving vehicle's box against the player's body, with its
       attribute (30 car and Benz, 31 bike, 32 tank). Corners in authored
       order; returns 1 when a limb touched it. */
    int (*patcar_impact)(void *,const float corners[8][3],const float centre[3],const float previous[3],int attribute);
    /* 0a1824: the tanks' body, its box and contact attribute, from the
       prepared tank_solid.bin; none in a mission without tanks. */
    const struct TankSolidShape *tank_shape;
    int (*police_obstacle)(void *,const float *,const float *,float *);
    int (*dog_obstacle)(void *,const float *,const float *,float *);
    int (*police_floor)(void *,const float *,const float *,unsigned,float *);
    void (*police_aim)(void *,int,float *);
    void *formation_groups;int formation_group_count; /* borrowed pool for 0742a0 arbitration */
    struct Gang *crowd_first; /* mobile police/agent squads, rebuilt after pool compaction */
    float target[3],velocity[3],history[30][3];
    float spawn_view[12];int spawn_fov;
    int history_at,history_valid,player_state;float player_speed;
    int vulnerable,warning,report,police_attack;
    /* 8c2c54f4, 8c2c380c and 8c1b4d9c as the squads read them, see gang_player_route */
    const void *held_graph;unsigned pick_clock;int filed_off,route_begun;
    const struct GLaunchList *launch; /* 2c55a8: the launch spots the mission script chose (event 0x26), or none */
} GangCombat;
/* Rival gang route AI, transcribed from the Dreamcast route task 0xc8 (FUN_8c071260, states 0x8c1b6e90, params 0x8c1b7e0c) and the
   route graphs of the mission set (+0x10, tools/jgs_graph.py -> setN_graph.bin 'GRA1'). */
typedef struct { float min[3], max[3], pos[3]; int nlinks, link0; } GNode;
typedef struct { int n, has_xf; float xf[12]; GNode *nodes; } GGraph;
typedef struct { int ngraphs; GGraph *g; } GArea;
/* A set's launch lists (source header +0x20): where Taban leaps from one
   ledge to the next. A spot is its place, a radius and the points a leap
   from it may land on. */
typedef struct { float pos[3], radius; int ntargets; const float *targets; } GLaunchSpot;
typedef struct GLaunchList { int n; const GLaunchSpot *spot; } GLaunchList;
typedef struct { GArea area[6]; int nlinks; int *link; float *lpos;   /* lpos = 3 floats per link (entry point) */
                 int nlaunch; GLaunchList *launch; GLaunchSpot *launch_spots; float *launch_points; } Graphs;
const GLaunchList *graphs_launch(const Graphs *G, int index);
int  graphs_load(Graphs *G, const char *path);
void graphs_free(Graphs *G);
/* FUN_8c06d91c: index of the node whose box holds pos (-1 none) */
int  graph_node_at(const GGraph *g, const float *pos);
/* FUN_8c03c254: the graph of `area` whose node holds the player (0 = none) */
const GGraph *graphs_pick(const Graphs *G, int area, const float *ppos);

#define GANG_MAX_MEMBERS 8
#define GANG_MAX_WAYPOINTS 32   /* type 8/24 FUN_8c0997b4 routes contain as many as 28 source entries */
typedef struct { float fraction; unsigned pressed; } GangClock;
/* Route vehicle task words: PatCar (type 11), Bike (12) and Benz (14)
   share the route task 072adc and this record. Offsets are the PatCar's:
   owner +78 angles; route task +7c planned position, +94 braking distance,
   +ac contact normal, +b8 turn rate; unit +9c/+a0/+a4 state clocks, +ac/+b8
   visual heading, +c4/+c8 latches, +10c clip end. One vehicle per group,
   in m[0]. Angles stay BAM task words. */
typedef struct {
    int turn_action;                 /* unit +c4: action latched when a turn clip starts */
    int angles[3];                   /* pitch, yaw, roll */
    int visual_yaw,turn_offset,turn_rate;
    int counter,previous_state,crash_state;
    int last_contact;                /* unit +c8: partner of the last handled crash, -1 none */
    int contact;                     /* partner found by gang_patcar_contacts, 0 none */
    float clip_end,blend,brake_distance,loop; /* unit +110: driving clip clock */
    float planned[3],normal[3];
    float push[2];                   /* 06de28 result for the pending contact, x and z */
    float centre[3],previous[3];     /* hit box centre at the last two registrations */
    unsigned short serial;           /* contact id, never 0 */
    unsigned char coast,queued,side,body,touched;
    unsigned char airborne;          /* route +a8: frames since the last floor contact, saturating */
} PatCarState;
int gang_clock_steps(GangClock *clock,float dt,unsigned pressed);
unsigned gang_clock_pressed(GangClock *clock);
typedef struct {
    union { struct {
        unsigned token;int slot,jumps,player_state,old_anim,old_motion,turn_wait,grounded;
        float near,vy,distance,blend,gait,old_frame,previous[3],recoil[3];
        float body[3]; /* where 0749c4 registered the body: the place shown one update ago */
        unsigned char dog,para,riot,killer,bomb,fire,kairiki;
        /* The stride in hand, 0749c4 to 0746f4: the dogs walk through it as
           every other family does (094ba8). */
        float next_feet[3],last_wall[3];unsigned char wall_choice,stride;
        int pitch; /* +0x78 as the last stride left it (0746f4); a leap reads it (0755b8, 075328) */
        float moved; /* the last step's x times its z (076764 reads +0x6c against +0xe0) */
        union {
            struct {float walk_frame,pose_frame,gas_pose_frame;}; /* Kidoutai gait/throw clocks */
            EnemyHandFlames flames; /* Bomb-B children, no larger actor pool */
            struct {int pace_end,pace_yaw,head;float pace_origin[3];}; /* a dog's beat, 09521c */
            /* A parachute trooper's machine-gun motion over its firing clip:
               +1e0 while it is laid on, its frame +1f0 (07ca9c, 07cef4). */
            struct {float firing_frame;int firing;};
        };
    } police;
    struct {
        int old_state,old_motion,turn_wait,variant;
        float blend,gait,old_frame,cycle_frame,old_yaw;
        int pitch,wall_choice;float wall_pos[3]; /* rec +0x78; task +0xe8, +0xdc */
        float want[3]; /* Taban, task +0x80: the place he has walked to; the one shown follows by a sweep */
        float jump[3],jump_dir[3],jump_vy;int falling; /* his leap: task +0xe0, +0xf0, +0xec, +0x16c */
    } chief;
    struct {int initialized;float vy;} floor;
    struct {
        float walk[3],vy;int moved; /* +0xd0: where it has driven to; the place shown follows an update later */
        int solid,body; /* 0a2ff4: this update the tank wants its solid, or registered its body */
    } tank;
    struct {
        int angles[3],target,choice,old_anim;
        float pending[3],normal[3],walk_frame;
        RivalTerrain terrain;
    } solo;
    struct {
        int angles[3],target,beam,body;
        float pending[3],normal[3],blend;
        RivalTerrain terrain;
    } sniper;
    struct {int delay,arc[3],yaw[3];float scale,frame;unsigned texture;} denki;
    PatCarState patcar;
    }; /* Mutually exclusive actor controllers; no larger member pool. */
    float off[3], pos[3], yaw, frame;
    int flags, motion;
    /* Formation-member state.  Rocket uses primary AI +0x114, primary
       animation +0x116 and overlay +0x118/+0x119 (FUN_8c099adc).
       Tank uses AI +0xdc, animation +0xe2, speed +0x84, torso aim +0x100
       and aim/body turn ramps +0x104/+0x170 (FUN_8c0a181c). */
    int state, anim, overlay, secondary_anim, timer;
    float secondary_frame;
    union {
        EnemyGun gun;
        struct {float vy,wall_normal[3];} dive; /* 075328, unarmed pursuit members */
    };
    float speed;
    int aim, aim_step, turn_step;
    float pitch,roll,visual_yaw; /* source +78/+80/+a4 (Rocket +f0/+f8); radians at renderer boundary */
} GangMember;   /* 0x278 skater: +0x3c flags, formation offset, pose */
typedef char gang_chief_fits_member[sizeof(((GangMember *)0)->chief)<=sizeof(((GangMember *)0)->police) ? 1:-1];
typedef struct Gang {
    struct Gang *formation_lead,*formation_next; /* original route group +ec/+f0 */
    struct Gang *crowd_next;
    unsigned crowd_members; /* registered member bits, with their combined XZ bounds */
    unsigned pending_strides; /* resolved feet to publish before the next group update */
    float crowd_min_x,crowd_max_x,crowd_min_z,crowd_max_z;
    int floor_initialized; /* route proxy: perform initial placement once */
    /* 07283c leader floor result. goal is the leader's own place (+0x80) once
       the squad was stopped with a stride still queued: held says it waits. */
    struct {float next[3],normal[3],goal[3];unsigned flags;int held,pitch;} route_stride; /* pitch: rec +0x78, Kairiki's leader only */
    int active, kind, type;             /* record kind (character bank) / record type (4 or 0x17: parameter block) */
    unsigned char solo_skin,solo_departed; /* ENEMY spawn +18, model switch at 0dfe5e */
    int solo_contact,solo_drops; /* previous body pass / pending 0e0580 emission */
    unsigned parent_handle, *parent_flags; /* source record parent +18 / +6e; not inferred from AI state numbers */
    unsigned graffiti_handle; const GfoProgress *graffiti; /* source group +108, separate from parent +6e */
    float arrow_frame; /* owner +110; rival skaters use actor +270 */
    const float *par;                   /* 0x8c1b7e0c / 0x8c1b7e80 */
    float pos[3], dir[3], speed, vy;    /* group object +0x6c pos, +0x9c heading, rec +0x84 speed, +0x88 vertical */
    float target[3]; int target_player; /* +0xd4 target (player position or node waypoint) */
    int state, saved, timer, cnt;       /* task +0x70, +0x74, +0x78, rec +0x98 */
    int node, flags;                    /* rec +0x8c, +0xd0 */
    float lastnode[3];                  /* task +0xac */
    const GGraph *graph;                /* 0x8c2c54f4 at spawn */
    int path[32], npath, pathi, log_state; /* 070bc4: a ring of 64 descriptors, two per hop */
    const Graphs *routes; int route_phase; /* borrowed link portals; centre/portal cursor */
    int route_node, plan_dst; /* the cursor's own node (descriptor +0); rec +0xe4, the node the route leads to */
    int trig; float quad[8]; float pprev[3]; int have_prev;
    int hit; float hit_dx, hit_dz;
    int mode; int burst_left; union { struct { float wp[GANG_MAX_WAYPOINTS][3], wp_speed[GANG_MAX_WAYPOINTS], wp_aux[GANG_MAX_WAYPOINTS]; int wp_action[GANG_MAX_WAYPOINTS]; }; TabanAttack taban; struct {const unsigned char *entries;unsigned count;unsigned char state[256],timer[256];} mines; }; int nwp, wpi, action, next_action, unit_state; float tgt_yaw, route_brake; int tagprog, tag_ticks, tagged;   /* modes: 1 solo skater, 2 Onishima patrol, 3 ground mover, 4 helicopter, 5 sniper, 6 Denki, 7 Rocket route formation, 8 Tank route, 9 Taban */      /* attacks that connected this tick (consumed by main.c like the squads') */            /* +0xc4 trigger kind, +0xc8 quad (4 xz points) */         /* rec +0x90 descriptor chain: nodes to visit */
    int nmem; GangMember m[GANG_MAX_MEMBERS];
    /* Helicopter task fields kept separate from the generic patrol shell. */
    int heli_angles[3],heli_yaw_target,heli_yaw_old,heli_bank,heli_turn;
    int heli_crash_entry,heli_brake_steps,heli_contact;
    float heli_candidate[3],heli_hit[3];
    float heli_body_previous[3];int heli_body_valid;
    HeliDestruction wreck;
    HeliDestructionEvents wreck_events;
    GangCombat *combat; /* borrowed for one world tick; never a member address */
    int fire_clock,fire_cursor,fire_left,fire_delay,fire_state;
    /* The tank leader (0a3844): its own place (+0x80) and the sweep asked for
       it (+0xc4), its heading (rec +0x7c), the braking run to the point ahead
       (+0x94, +0x98) and the state its step counts belong to (+0x72). */
    struct {float walk[3],brake_distance;int yaw,brake_ticks,old_state,queued;RivalTerrain probe;} tank;
    int heli_missile_cooldown,heli_missile_index,heli_missile_left,heli_missile_delay;
} Gang;
/* Original route renderers 07fd8c (PatCar), 083698 (Bike), 0acf98 (Benz).
   Use before pose preparation as well as drawing; waiting owners stay live. */
static inline int gang_mover_hidden(const Gang *g)
{return g->mode==3 && (g->flags&0x120);}
/* 0ad9c8 -> 0b6990: a Benz that has parked on its route is a solid of the
   level, the one the mission bank's parked Benz use (1b644c). The source
   registers it every frame from the one its last clip ends, carries it
   along while the car still slides, and has the car's own sweep skip it
   (07f344 and its Benz twin compare the contact's owner). The port waits
   until the car is at rest: one registration, never moved, and no car ever
   meets its own solid, because a car at rest sweeps nothing. From the end
   of its last clip to that rest (a slide of up to 35 frames in the two
   missions that have such cars) the port's car has no body at all. */
static inline int gang_route_solid(const Gang *g)
{
    return g->active && g->mode==3 && g->kind==14 && (g->flags&0x800a0)==0x80000 &&
        g->speed==0.f && g->vy==0.f;
}
static inline unsigned gang_route_serial(const Gang *g)
{return g->m[0].patcar.serial;}
/* 0a1ca0 and 0a20fc, a tank's own view test (06dcf0 with 1c8f9c +0x14 and
   +0x18): its sphere in the camera's cone and no deeper than this. A tank
   that fails it is marked (0x10000), and one that waits hidden is let out.
   The port draws its tanks no farther than gang_view_gate says. */
#define TANK_VIEW_FAR 800.f
/* 06dd7c tests the actor's local bounding sphere. Its camera-depth class
   selects the model and fade. Equal thresholds give a hard cut. */
typedef struct {float near,fade,far,centre[3],radius;} GangViewGate;
static inline GangViewGate gang_view_gate(const Gang *g)
{
    switch(g->mode) {
    case 1:return (GangViewGate){100.f,250.f,400.f,{0.f,10.342f,0.f},10.f};
    case 6:return (GangViewGate){400.f,400.f,500.f,{0.f,10.342f,0.f},10.f};
    case 9:return (GangViewGate){100.f,300.f,600.f,{0.f,8.68270016f,0.f},8.f};
    case 2:return (GangViewGate){100.f,300.f,600.f,{0.f,7.89650011f,0.944500029f},7.62f};
    case 7:return (GangViewGate){150.f,300.f,700.f,{0.f,8.682700157f,-.4147999883f},9.f}; /*099ed4 /1c777c,1c7714*/
    case 5:return (GangViewGate){400.f,400.f,500.f,{0.f,10.3420000076f,0.f},10.f}; /*09c2d0 ->06dcf0 /1c8568*/
    case 3:
        if(g->kind==11)return (GangViewGate){300.f,300.f,700.f,{0.f,5.22945976f,-14.7595596f},30.f};
        if(g->kind==12)return (GangViewGate){300.f,300.f,700.f,{0.f,4.73820019f,1.10000002f},12.f};
        return (GangViewGate){300.f,300.f,700.f,{0.f,5.60960007f,-13.9448004f},33.f};
    case 4:
        if((g->flags&0x1000000) && g->wreck.state>=17)
            return (GangViewGate){600.f,600.f,800.f,{-20.f,20.f,-5.f},97.f};
        return (GangViewGate){600.f,600.f,800.f,{0.f,11.5265999f,-16.2800007f},97.f};
    case 8:return (GangViewGate){500.f,500.f,500.f,{0.f,13.6167002f,0.83099997f},39.f};
    case 10:return (GangViewGate){0};
    default:
        switch(g->kind) {
        case 2:return (GangViewGate){100.f,300.f,600.f,{0.f,6.21f,.4635f},9.f};
        case 6:return (GangViewGate){200.f,400.f,700.f,{0.f,14.3245f,1.2445f},14.42f};
        case 7:return (GangViewGate){100.f,400.f,700.f,{0.f,8.6827f,0.f},8.f};
        case 9:case 25:return (GangViewGate){100.f,300.f,600.f,{0.f,9.2442f,-.5054f},10.f};
        default:return (GangViewGate){100.f,300.f,600.f,{0.f,8.6827f,0.f},8.f};
        }
    }
}
#if JGR_PORTABLE_ASSETS
extern float GANG_PAR_A[24] __asm__("jgr_ptr_bomb_source_GANG_PAR_A");
extern float GANG_PAR_B[24] __asm__("jgr_ptr_bomb_source_GANG_PAR_B");
#else
extern const float GANG_PAR_A[24], GANG_PAR_B[24];
#endif
void gang_spawn(Gang *g, int kind, int type, const float *pos, float yaw, int nmem, const GGraph *graph, int trig, const float *quad);
void gang_spawn_solo(Gang *g, int kind, const float *pos, float yaw, int entries, int trig, const float *quad);   /* types 18/19/20 */
void gang_solo_view(Gang *,int,const float view[16],const NpcVisibility *lens);
void gang_spawn_patrol(Gang *g, int kind, const float (*wp)[3], int nwp, float yaw, int trig, const float *quad);   /* type 17: Onishima patrolling source 16-byte waypoints (FUN_8c085ba0) */
/* A route vehicle's clip lengths by unit state (kind 11, 12 or 14), read
   from the resident model. The Bike has 17 states, the cars 16. */
void gang_patcar_clips(int kind,const unsigned short frames[17]);
/* After every group has ticked: contacts between the vehicles' boxes. */
#define GANG_PATCAR_PAIRS 16
void gang_patcar_contacts(Gang *gangs,int count);
void gang_spawn_mover(Gang *g, int kind, const float (*wp)[3], const float *speed, const int *action, int nwp, int trig, const float *quad);   /* types 11/12/14: FUN_8c072adc; source 20-byte waypoint loop */
/* 0a50d4, the helicopter's clip routine while no other clip plays: the level
   clip while it stands in the air, the nose-down clip of forward flight from
   2.3148 a tick up, and between the two a blend by the speed. Returns the
   share of the forward clip. */
static inline float gang_heli_cruise(const Gang *g)
{ return g->speed==0.f ? 0.f:g->speed<2.31481481f ? g->speed/2.31481481f:1.f; }
void gang_spawn_heli(Gang *g, int kind, const float (*wp)[3], const float *speed, const float *route_attr, const int *flags, int nwp, int trig, const float *quad);   /* types 13/15/32: FUN_8c0a5da4; source 24-byte 3D route */
void gang_spawn_sniper(Gang *g, const float *pos, float yaw, int rank, int trig, const float *quad);   /* type 16: FUN_8c09beb8/FUN_8c09c158 */
void gang_spawn_denki(Gang *g, const float *pos, float yaw, int trig, const float *quad);   /* type 22: FUN_8c0fd0c4/FUN_8c0fd374 */
void gang_spawn_rocket(Gang *g, int kind, const float (*wp)[3], const float *speed, const float *route_attr, const int *flags, int nwp, int trig, const float *quad, const float *player);   /* types 8/24: FUN_8c0997b4/FUN_8c0970b4 */
void gang_spawn_tank(Gang *g, const float (*wp)[3], const float *speed, const float *route_attr, const int *flags, int nwp, int trig, const float *quad);   /* type 10: FUN_8c0a135c/FUN_8c0a3844 */
void gang_spawn_taban(Gang *g, const float *pos, float yaw, const GGraph *graph, int trig, const float *quad);   /* type 21: FUN_8c0f92b8/FUN_8c0f9580 */
void gang_spawn_mines(Gang *,const unsigned char *,unsigned);
void gang_backtag(Gang *g, const float *ppos, float pyaw, int spray_pressed);   /* R presses close behind a mode-1 skater (0x1d per press, done at 0x120) */
int gang_take_legacy_tag(Gang *g); /* one-shot shell tally; not original graffiti-object completion */
void gang_crowd_begin(GangCombat *combat,Gang *groups,int count,const float player[3]);
int gang_compact(Gang *groups,int count);
void gang_tick(Gang *g, const Graphs *G, int area, const float *ppos, float pspeed, int player_off_graph, int police_attack, float (*ground)(void *, float, float, float), void *gctx);
extern int (*gang_wall)(void *ctx, const float *from, const float *to);   /* optional: 1 when the segment hits a collider (FUN_8c06df9c avoidance stand-in) */
/* 0b648c adapter: queue result is consumed by the NEXT helicopter update.
   mask is the original job +24 word (1 landing, 3 approach). */
extern int (*gang_heli_probe)(void *,const float *,const float *,unsigned,float *);
/* 0c4d0c point query: 0 none, 1 unpainted, 2 revealing/completed. */
extern int (*gang_landing_tag)(void *,const float *,float *);
int  gang_reports_police(const Gang *g);   /* state 7 without a leader: FUN_8c0d8080 report */
void gang_parent_finish(unsigned *flags,int state,int children); /* 070454: completion once the child chain is empty */
enum { GANG_TAG_REGISTER=1,GANG_TAG_DRAW=2 };
unsigned gang_graffiti_policy(const Gang *,const GangMember *);
unsigned gang_graffiti_member_tick(const Gang *,GangMember *);
int gang_graffiti_arrow(const Gang *,const GangMember *); /* -1 absent, 0 green, 1 red */
/* Families with the original per-member controller and channel poses. */
static inline int gang_source_member(const Gang *g)
{return g->kind==6 || g->kind==9 || g->kind==25 || g->kind==5 || g->kind==23 || g->kind==0 || g->kind==2 || g->kind==3 || g->kind==29 || g->kind==4 || g->type==7;}
/* Mobile Keikan, their dogs, suited agents and both troopers from the Bomb
   family: 071260 leads the squad and the members run the Keikan's routines
   (the dogs' table 1ba4f4 shares states 2 to 4 and 8 to 16). */
static inline int gang_police_pursuit(const Gang *g)
{return g->mode==0 && (g->kind==0 || g->kind==2 || g->kind==3 || g->kind==5 || g->kind==23);}
/* The moving Kidoutai, the flame troops and Kairiki have states of their own
   for their attacks (1b7790, 1b89c0, 1b9c38), and follow, speed up, withdraw
   and step through the Keikan's routines (074f30, 075550, 0749c4). */
static inline int gang_follow_squad(const Gang *g)
{return gang_police_pursuit(g) || (g->mode==0 && (g->kind==4 || g->kind==6 || g->kind==9 || g->kind==25));}
int gang_taban_motion(const Gang *);
int gang_taban_gait_motion(void);
/* Parachute troops run 071260's route leader, as the mobile police do. */
static inline int gang_para_squad(const Gang *g)
{return g->mode==0 && g->type==7;}
/* The one graph the enemies read (8c2c54f4) is the last that held the
   player. 03c140 starts a mission on the first graph of the player's area,
   or of the last area that has one. 03c254 then looks, every fourth update,
   through the graphs of the player's area for one that holds the player, and
   leaves the graph alone when none does: a squad goes on over it while the
   player rides a rail or a roof. 070054, the squads' manager, files the
   player's node in that graph (8c1b4d9c) once the squads have run: in each
   tick they are told whether the player stood on it the tick before.
   `picked` is this update's search, NULL when no graph holds the player.
   Returns the graph and, in *off, what the squads are told. */
static inline const GGraph *gang_player_route(GangCombat *combat,const Graphs *G,int area,const GGraph *picked,const float *player,int *off)
{
    if(!combat->route_begun) {
        combat->route_begun=1;combat->held_graph=NULL;combat->pick_clock=0;combat->filed_off=1;
        if(G) {
            if(area>=0 && area<6 && G->area[area].ngraphs)combat->held_graph=&G->area[area].g[0];
            else for(int a=0;a<6;a++)if(G->area[a].ngraphs)combat->held_graph=&G->area[a].g[0];
        }
    }
    if(!(++combat->pick_clock&3) && picked)combat->held_graph=picked;
    *off=combat->filed_off;
    combat->filed_off=!combat->held_graph ||
        (picked!=combat->held_graph && graph_node_at(combat->held_graph,player)<0);
    return combat->held_graph;
}
/* Every squad leader, Kairiki's, Taban and Onishima look their own place up
   in that graph (071260, 08ba30, 0f9b60, 085ba0). */
static inline void gang_player_graph(Gang *g,const GGraph *current)
{
    int routed=gang_police_pursuit(g) || g->kind==4 || g->kind==6 || g->kind==9 || g->kind==25 || g->kind==21 || gang_para_squad(g) || g->mode==2;
    if(routed && current!=g->graph) {
        /* The source stores linked routes; our route stores node indices.
           Invalidate them when the player crosses into another graph. */
        g->npath=g->pathi=g->route_phase=0;g->node=-1;g->plan_dst=-1;
        /* Onishima replans in his own state when the ring is gone (0862f8). */
        if(g->mode!=2) {
            if(g->kind==6){if(g->state==3 || g->state==4)g->state=2;}
            else if(g->state>=4 && g->state<=6)g->state=3;
        }
    }
    if(!g->graph || routed)g->graph=current;
}
int gang_riot_overlay(const GangMember *);
float gang_riot_frame(const GangMember *);
float gang_riot_overlay_frame(const GangMember *);
int gang_police_motion(const GangMember *);
void gang_fire_overlay(const GangMember *,int *,float *,int *,float *);
int gang_kairiki_body(const GangMember *);
int gang_police_gait_motion(const GangMember *);
float gang_dog_turn_frame(const GangMember *);
void gang_member_matrix(const Gang *,const GangMember *,float root[16]); /* row-major T*Y*-X*-Z */
#endif
