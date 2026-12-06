#include "diagnostics.h"
#include <pspkernel.h>
#include <malloc.h>
#include <string.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "npc.h"
#include "charanim_scope.h"
#include "charpose.h"
#include "npc_me.h"
#include "tank_orders.h"
#include "gang.h"
#include "asset_progress.h"
#include "player.h"
#include "group_data.h"
#include "npc_vehicle_collision.h"
#include "tank_solid.h"
#include "npc_audio.h"
#if JGR_PORTABLE_ASSETS
#include "source_data_npc_audio_tables.inc"
#else
#include "generated/source_data/npc_audio_tables.inc"
#endif
#include "npc_visibility.h"
#include "source_trs.h"

typedef char NpcProxyBudgetMatches[(NPC_OCCLUSION_MAX_PROXIES==STAGE_PED_PROXY_MAX) ? 1:-1];
static int pedestrian_occlusion_enabled=NPC_OCCLUSION_PROXIES;
static NpcOcclusionProfile occlusion_profile,occlusion_totals;
#define NPC_OCC_ADD(field,value) do{occlusion_profile.field+=(value);occlusion_totals.field+=(value);}while(0)
void npcs_occlusion_mode(int mode)
{pedestrian_occlusion_enabled=mode==NPC_OCCLUSION_PROXIES || mode==NPC_OCCLUSION_AGGRESSIVE ? mode:!!mode;}
int npcs_occlusion_enabled(void){return pedestrian_occlusion_enabled;}
static void pedestrian_occlusion_collect(void)
{unsigned counts[2];chars_ped_occlusion_profile(counts);NPC_OCC_ADD(late_tested,counts[0]);NPC_OCC_ADD(late_hidden,counts[1]);}
void npcs_occlusion_totals(NpcOcclusionProfile *out){pedestrian_occlusion_collect();*out=occlusion_totals;}
void npcs_occlusion_profile(NpcOcclusionProfile *out)
{pedestrian_occlusion_collect();*out=occlusion_profile;memset(&occlusion_profile,0,sizeof occlusion_profile);}
void npcs_occlusion_preparation_us(unsigned elapsed)
{NPC_OCC_ADD(query_us,elapsed);}
#include "pedestrian_me.h"
#include "pedestrian_memory.h"
typedef struct {
    struct {const Ped *p;unsigned char occluded[(MAX_PED+7)/8];} state;
    const Chars *people;const Stage *stage;const Collision *collision;
    float eye[3];unsigned cones,next,count;int aggressive,proxies,ready;
    unsigned short indices[MAX_PED];
    NpcOcclusionProfile profile;
} __attribute__((aligned(64))) PedestrianOcclusionJob;
static PedestrianOcclusionJob pedestrian_occlusion_job,pedestrian_occlusion_replay;
static Npcs *pedestrian_occlusion_owner;
static int pedestrian_occlusion_async;
typedef char PedOcclusionBudget[(sizeof pedestrian_occlusion_job+sizeof pedestrian_occlusion_replay+64<=PED_OCCLUSION_WORK_BYTES)?1:-1];
#define PED_OCC_ADD(field,value) (j->profile.field+=(value))
static int pedestrian_occlusion_one(void *arg)
{
    PedestrianOcclusionJob *j=arg;
    if(j->next>=j->count)return 1;
    unsigned i=j->indices[j->next++];const Chars *people=j->people;const Stage *stage=j->stage;
    const Collision *collision=j->collision;const float *eye=j->eye;
    int aggressive=j->aggressive,proxies=j->proxies,ready=j->ready;unsigned cones=j->cones;
        const Ped *p=j->state.p+i;
        if(proxies && i<MAX_PED && cones) {
            /* The selected blockers represent bus bodies and roof surfaces.
               A torso inside an actual blocker shadow skips preparation and
               draw together. Missing/ambiguous coverage always stays visible. */
            const float torso[3]={p->x,p->y+8.5f,p->z};unsigned tests=0;
            int hidden=stage_ped_proxy_occluded(stage,torso,&tests);
            PED_OCC_ADD(tested,1);PED_OCC_ADD(proxy_tests,tests);
            if(hidden) {
                j->state.occluded[i>>3]|=(unsigned char)(1u<<(i&7));
                PED_OCC_ADD(proxy_blocked,1);PED_OCC_ADD(hidden,1);j->profile.kept--;return 0;
            }
        }
        if(aggressive && i<MAX_PED) {
            /* Retained only for the historical feature13 diagnostic.
               This budget-dependent policy is never the gameplay default. */
            const float torso[3]={p->x,p->y+8.5f,p->z};
            ColRenderOcclusionStats work={0};
            int result=col_render_occlusion(collision,eye,torso,&work);
            PED_OCC_ADD(tested,1);PED_OCC_ADD(rays,1);
            PED_OCC_ADD(ray_triangles,work.triangle_tests);PED_OCC_ADD(ray_steps,work.steps);
            PED_OCC_ADD(ray_blocked,result==COL_RENDER_BLOCKED);
            PED_OCC_ADD(ray_uncertain,result==COL_RENDER_UNCERTAIN);
            PED_OCC_ADD(ray_unavailable,result==COL_RENDER_UNAVAILABLE);
            if(result==COL_RENDER_BLOCKED || result==COL_RENDER_UNCERTAIN) {
                j->state.occluded[i>>3]|=(unsigned char)(1u<<(i&7));
                PED_OCC_ADD(hidden,1);j->profile.kept--;return 0;
            }
        }
        /* The all-motion box contains its root. If even that point is
           exposed, avoid building a yaw matrix and testing a larger box. */
        const float origin[3]={p->x,p->y,p->z},zero[3]={0};
        if(ready && i<MAX_PED && stage_actor_occluded(stage,origin,zero)) {
            float co=cosf(p->yaw),si=sinf(p->yaw);
            float root[16]={co,0,si,p->x,0,1,0,p->y,-si,0,co,p->z,0,0,0,1};
            float center[3],extent[3];
            if(chars_actor_visible(people,p->pmodel,root) &&
               chars_actor_bounds(people,p->pmodel,root,center,extent)) {
                PED_OCC_ADD(tested,1);
                if(stage_actor_occluded(stage,center,extent)) {
                    j->state.occluded[i>>3]|=(unsigned char)(1u<<(i&7));
                    PED_OCC_ADD(hidden,1);j->profile.kept--;return 0;
                }
            }
        }
    return j->next>=j->count;
}
static int pedestrian_occlusion_step(void *arg)
{
    PedestrianOcclusionJob *j=arg;
    for(unsigned work=0,limit=j->proxies ? 8u:1u;work<limit;work++)
        if(pedestrian_occlusion_one(j))return 1;
    return 0;
}
#undef PED_OCC_ADD
void npcs_occlusion_begin(Npcs *s,const Chars *people,const Stage *stage,
                           const Collision *collision,const float eye[3])
{
    npcs_occlusion_finish();
    if(!s)return;
    npcs_view_finish();
    PedestrianOcclusionJob *j=&pedestrian_occlusion_job;
    memset(j,0,sizeof *j);j->state.p=s->p;
    j->people=people;j->stage=stage;j->collision=collision;memcpy(j->eye,eye,12);
    j->aggressive=pedestrian_occlusion_enabled==NPC_OCCLUSION_AGGRESSIVE;
    j->proxies=pedestrian_occlusion_enabled==NPC_OCCLUSION_PROXIES;
    j->cones=j->proxies ? stage_ped_proxy_count(stage):stage_actor_occluders(stage);
    j->ready=pedestrian_occlusion_enabled==NPC_OCCLUSION_CONSERVATIVE && j->cones>0;
    unsigned started=JGR_PROFILE_CLOCK();
    /* No geometry work means no dispatch, even with many active people.
       Compact candidate indices before dispatch; keep diagnostic counts for
       the whole list, including records beyond the bounded culling mask. */
    if(people && people->base)for(int i=0;i<s->count;i++) {
        const Ped *p=s->p+i;
        if(!p->active || !p->near || p->list>=1000 || p->pmodel<0 || (p->squad && !p->seen))continue;
        j->profile.candidates++;
        if(i<MAX_PED && (j->aggressive || j->ready || (j->proxies && j->cones)))j->indices[j->count++]=(unsigned short)i;
    }
    j->profile.kept=j->profile.candidates;
    pedestrian_occlusion_replay=*j;pedestrian_occlusion_owner=s;s->occlusion_count=0;
    pedestrian_occlusion_async=j->count && pedestrian_me_begin(pedestrian_occlusion_step,j,sizeof *j);
    NPC_OCC_ADD(query_us,JGR_PROFILE_CLOCK()-started);
}
void npcs_occlusion_finish(void)
{
    Npcs *s=pedestrian_occlusion_owner;if(!s)return;
    unsigned started=JGR_PROFILE_CLOCK();
    PedestrianOcclusionJob *j=&pedestrian_occlusion_job;
    int complete=pedestrian_occlusion_async ? pedestrian_me_poll():0;
    if(complete!=1) {
        if(complete<0)pedestrian_me_cancel();
        j=&pedestrian_occlusion_replay;
        while(!pedestrian_occlusion_step(j)){}
        /* Proxies and pedestrians remain borrowed until the bounded worker
           chunk acknowledges cancellation; CPU replay overlaps that chunk. */
        if(complete<0)pedestrian_me_finish();
    }
    pedestrian_occlusion_owner=NULL;pedestrian_occlusion_async=0;
    memcpy(s->occluded,j->state.occluded,sizeof s->occluded);
    s->occlusion_people=s->p;s->occlusion_bank=j->people;s->occlusion_stage=j->stage;s->occlusion_count=s->count;
    /* Commit counters on the main thread, never into cache lines shared by
       the worker and renderer. */
#define PED_OCC_COMMIT(field) NPC_OCC_ADD(field,j->profile.field)
    PED_OCC_COMMIT(candidates);PED_OCC_COMMIT(tested);PED_OCC_COMMIT(proxy_tests);
    PED_OCC_COMMIT(proxy_blocked);PED_OCC_COMMIT(hidden);PED_OCC_COMMIT(rays);
    PED_OCC_COMMIT(ray_triangles);PED_OCC_COMMIT(ray_steps);PED_OCC_COMMIT(ray_blocked);
    PED_OCC_COMMIT(ray_uncertain);PED_OCC_COMMIT(ray_unavailable);PED_OCC_COMMIT(kept);
#undef PED_OCC_COMMIT
    NPC_OCC_ADD(frames,1);NPC_OCC_ADD(enabled_frames,pedestrian_occlusion_enabled!=0);
    NPC_OCC_ADD(aggressive_frames,j->aggressive);NPC_OCC_ADD(proxy_frames,j->proxies);
    NPC_OCC_ADD(occluders,j->cones);NPC_OCC_ADD(query_us,JGR_PROFILE_CLOCK()-started);
}
void npcs_prepare_occlusion(Npcs *s,const Chars *people,const Stage *stage,
                           const Collision *collision,const float eye[3])
{npcs_occlusion_begin(s,people,stage,collision,eye);npcs_occlusion_finish();}
static int pedestrian_hidden(const Npcs *s,const Chars *people,int index)
{
    return pedestrian_occlusion_enabled && (unsigned)index<MAX_PED &&
        s->occlusion_people==s->p && s->occlusion_bank==people &&
        s->occlusion_count==s->count && (s->occluded[index>>3]&(1u<<(index&7)));
}

static int parked_police(const Ped *p){return (p->type==26 || p->type==27 || p->type==29) && p->pose!=0;}
static float ped_view_alpha(const Ped *p){return p->view_alpha<0.f ? 0.f:p->view_alpha>0.f ? p->view_alpha:1.f;}
static void parked_police_matrix(Ped *p,const float rotation[3])
{
    /* 092594 / 0af51c -> 093260: keep authored height, pitch/roll and yaw+8000.
       A one-position formation member has spare waypoint storage. Cache
       its fixed matrix there, as the original task does on its first tick. */
    int32_t angles[3];for(int i=0;i<3;i++)angles[i]=(int32_t)lrintf(rotation[i]*(65536.f/6.283185307179586f));
    angles[1]+=32768;
    source_trs((float[3]){p->x,p->y,p->z},angles,(float[3]){1,1,1},p->parked.matrix);
    if(p->type==29) {
#if JGR_PORTABLE_ASSETS
#include "source_data_mixed_npc_c__local_0.inc"
#else
#include "generated/source_data/npc_c__local_0.inc"
#endif
        source_point(p->parked.matrix,local,p->parked.center);
    }
}
static int foot_bank(const Ped *p)
{
    if(p->pose || p->list<1000 || p->list>=2000)return -1;
    return p->type==26 ? 0:p->type==27 ? 1:p->type==29 ? 2:-1;
}
int npcs_load_vehicle_models(Npcs *s,Collision *world,const Chars *actors)
{
    /* 0aed90 (Benz) and 0929bc (formation patrol car, pose 1; bus, any
       other pose) give every parked vehicle task its own solid tree. */
    int parked=0;for(int i=0;i<s->count;i++)parked+=parked_police(s->p+i);
    if(parked && !s->vehicle_collision) {
        s->vehicle_collision=npc_vehicle_collision_load(world,parked);
        if(!s->vehicle_collision)return -4;
        int slot=0;
        for(int i=0;i<s->count;i++) {
            const Ped *p=s->p+i;if(!parked_police(p))continue;
            int kind=p->type==29 ? NPC_SOLID_BENZ:p->pose==1 ? NPC_SOLID_CAR:NPC_SOLID_BUS;
            if(npc_vehicle_collision_bind(s->vehicle_collision,slot++,i,kind,NULL)) {
                npc_vehicle_collision_free(s->vehicle_collision);s->vehicle_collision=NULL;return -4;
            }
        }
    }
    const char *const files[]={"foot_officer.jgc","foot_riot.jgc","foot_agent.jgc"};
    for(int i=0;i<s->count;i++) {
        int foot=foot_bank(s->p+i),err=0;
        if(foot>=0 && !s->foot_models[foot].h) {
            const Ped *p=s->p+i;
            const Chars *owner=actors && actors->h && (unsigned)p->ch<actors->h->n_chars &&
                               actors->chars[p->ch].nbones ? actors:NULL;
            err=chars_load_sharing(s->foot_models+foot,files[foot],owner,0);
        }
        else if(parked_police(s->p+i) && !s->police_vehicles.h)err=chars_load(&s->police_vehicles,"policevehicles.jgc");
        if(err)return err;
    }
    return 0;
}
static void npcs_vehicle_collision_sync(Npcs *s)
{
    NpcVehicleCollision *c=s->vehicle_collision;if(!c || !c->dirty)return;
    c->dirty=0;
    for(int i=0;i<c->count;i++) {
        const Ped *p=s->p+c->cars[i].actor;
        /* 093260 publishes after flag 100 clears. 0933ac clears that flag
         * on the first visibility rejection, not on the first drawn frame.
         * Later visibility/LOD changes never disable an active solid. */
        npc_vehicle_collision_active(c,i,p->active && p->seen,p->parked.matrix);
    }
}
int npcs_vehicle_collision_error(const Npcs *s)
{return s->vehicle_collision && s->vehicle_collision->error;}
static void parked_police_rejected(Npcs *s,Ped *p)
{
    if(!p->seen){p->seen=1;if(s->vehicle_collision)s->vehicle_collision->dirty=1;}
}

/* 0933ac changes the persistent reveal/collision latch only on a rejection
   by 06dd7c/0c9d50. Test the native cone even on the spawn frame, before the
   first NPC tick. The PSP geometry frustum only matters when submitting. */
static int parked_benz_model(Npcs *s,Ped *p,const float view[16])
{
    if(!p->active || !view || !s->police_vehicles.h || !(s->vehicle_cone_inverse_cos>0.f))return -1;
    const float *c=p->parked.center;
    float depth=-(view[8]*c[0]+view[9]*c[1]+view[10]*c[2]+view[11]);
    int visible=depth>=-33.f && depth<=600.f;
    if(visible) {
        float x=view[0]*c[0]+view[1]*c[1]+view[2]*c[2]+view[3];
        float y=view[4]*c[0]+view[5]*c[1]+view[6]*c[2]+view[7];
        visible=(sqrtf(x*x+y*y)-depth*s->vehicle_cone_tan)*s->vehicle_cone_inverse_cos<=33.f;
    }
    p->visible=visible;
    if(!visible)parked_police_rejected(s,p);
    if(!visible || !p->seen || depth>=600.f)return -1;
    return depth<100.f ? 2:3;
}

static float ground_y(const Collision *col, float x, float y, float z)
{ ColHit h; return col_ground(col, x, y + 20.f, z, 0.f, 60.f, &h) ? h.p[1] : y; }

/* Runtime model tables populated by people1/2/3/5dat.  Stages 1, 2 and 5
   were read directly from 0x8c1b6718/68bc/6d74 after the original loader.
   Kogane/Benten retain the listed people1 entries in the global type table;
   their PSP banks append those exact shared roots after the local models. */
static int person_model(int stage, int type)
{
    static const signed char st1[24] = {
         0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,-1,-1,-1,14,15,16,17,18,19,20
    };
    static const signed char st2_type[18] = {24,25,26,27,28,29,30,31,37,38,45,46,47,49,52,53,54,55};
    static const signed char st3_type[23] = {17,18,19,20,21,22,23,30,31,32,33,34,35,36,39,40,41,48,50,51,56,57,58};
    if (stage == 1 && type >= 0 && type < 24) return st1[type];
    if (stage == 1 && type == 43) return 21;
    if (stage == 1 && type == 44) return 22;
    if (stage == 2) {
        static const signed char shared_type[5] = {0, 1, 4, 5, 6};
        for (int i = 0; i < 18; i++) if (st2_type[i] == type) return i;
        for (int i = 0; i < 5; i++) if (shared_type[i] == type) return 18 + i;
        if (type == 44) return 23;
    }
    if (stage == 3) {
        static const signed char shared_type[4] = {3, 4, 6, 12};
        for (int i = 0; i < 23; i++) if (st3_type[i] == type) return i;
        for (int i = 0; i < 4; i++) if (shared_type[i] == type) return 23 + i;
    }
    if ((stage == 5 || stage == 6) && type >= 59 && type <= 75) return type - 59;
    return -1;
}

/* people*.jgc stores the 31 motions reachable by an 11-node person:
   source normal[0..21,23,24], then special[0,1,2,5,6,7,8]. */
static int route_motion(int route)
{
    if (route >= 0 && route <= 21) return route;
    if (route == 23) return 22;
    if (route == 24) return 23;
    return 0;   /* source route 22 belongs to the separate three-node 0x2b/0x2c actors */
}

/* The common formation member has four animation substates selected by
   0x8c1ba190: idle, wind-up, attack, recover.  These are the exact local JGC
   slots obtained by relocating the source motion pointer tables used by the
   corresponding initializers (tools/enemy_motion_map.py). */
typedef struct { signed char motion[4], frames[4]; } SquadAnim;

#if JGR_PORTABLE_ASSETS
#include "source_data_npc_squad_anim.inc"
#else

#include "generated/source_data/npc_squad_anim.inc"

#endif

#define ANIM_KEIKAN SQUAD_ANIMS[0]
#define ANIM_KIDOUTAI SQUAD_ANIMS[1]
#define ANIM_PARA SQUAD_ANIMS[2]
#define ANIM_KILLER SQUAD_ANIMS[3]


static const SquadAnim *squad_anim(const Ped *p)
{
    if (p->ch == CH_POLICE) return &ANIM_KEIKAN;
    if (p->ch == CH_RIOT) return &ANIM_KIDOUTAI;
    if (p->ch == 27) return &ANIM_PARA;
    if (p->ch == 30) return &ANIM_KILLER;
    return 0;
}

/* FUN_8c092594 / 8c0af51c / 8c0af04c / 8c0ae97c / 8c0a1560 all consume
   entry zero as the leader anchor and create members from entries [1,count). */
static int rival_has_anchor(int type) { return type >= 26 && type <= 30; }
static int rival_is_common_member(const Ped *p)
{ return p->type == 28 || ((p->type == 26 || p->type == 27 || p->type == 29) && p->pose == 0); }

/* Exact model family selected by each creator.  Types 26/27/29 branch on the
   entry's final word: zero creates the shared animated member; non-zero
   creates that family's alternate object. */
static int rival_model(int type, unsigned pose)
{
    switch (type) {
    case 2: case 22: return CH_POLICE;
    case 8: return 46;                         /* 015_rocketdat root 2 */
    case 10: return 29;                        /* Tank, FUN_8c0a16f4 table 0x8c1b6160 */
    case 24: return 28;                        /* 015_rocketdat root 0 */
    case 26: return pose ? 26 : CH_POLICE;     /* patrol car / officer */
    case 27: return pose ? 26 : CH_RIOT;       /* 0af8b4: same parked car/bus roots as 0929bc */
    case 28: return 27;                        /* para, table 0x8c1b5e8c */
    case 29: return pose ? 36 : 30;            /* 0aed90 stationary Benz / Killer */
    case 30: return 29;                        /* tank, table 0x8c1b6160 */
    default: return CH_RIOT;
    }
}

typedef struct { int attacks, interval, initial, windup; } SquadPar;
static SquadPar squad_par(const Ped *p)
{
    /* Member blocks selected by the four source creators.  +0xc is the shot
       count, +0x14 the reload countdown, +0x1c the initial countdown and
       +0x20 the point at which the wind-up substate is requested. */
    if (p->type == 27) { SquadPar q = {3, 90, 0, 0}; return q; }       /* 0x8c1c9d00 */
    if (p->type == 28) { SquadPar q = {5, 3, 105, 45}; return q; }     /* 0x8c1c9c28 */
    if (p->type == 29) { SquadPar q = {5, 6, 105, 45}; return q; }     /* 0x8c1c9b88 */
    { SquadPar q = {2, 120, 105, 54}; return q; }                     /* 0x8c1ba120 */
}
static int squad_sound_kind(const Ped *p)
{return p->type==26?0:p->type==27?1:p->type==28?7:p->type==29?3:p->type==30?10:p->type;}



int npcs_load(Npcs *s, const char *path, const Collision *col, int all_active, int stage_id)
{
    memset(s, 0, sizeof *s);
    SceUID fd = sceIoOpen(path, PSP_O_RDONLY, 0777); if (fd < 0) return -1;
    char hdr[8];
    if(sceIoRead(fd,hdr,8)!=8){sceIoClose(fd);return -2;}
    int n;memcpy(&n,hdr+4,4);
    if (memcmp(hdr, "PED3", 4) || n < 0 || n > 4096) { sceIoClose(fd); return -2; }
    if(!n){sceIoClose(fd);return 0;}
    if (n > MAX_PED) n = MAX_PED;
    s->p = memalign(16, n * sizeof(Ped));if(!s->p){sceIoClose(fd);return -3;}memset(s->p, 0, n * sizeof(Ped));
    for (int i = 0; i < n; i++) {
        Ped *p = &s->p[i]; unsigned v[2], extra[2]; float f[2];
        sceIoRead(fd, v, 8);
        p->type = v[0]; int nwp = v[1];
        sceIoRead(fd, extra, 8); p->route = extra[0]; p->flags = extra[1];
        sceIoRead(fd, f, 8);
        p->yaw = f[0]; p->speed = f[1] >= 0.f ? f[1] : 0.278f;
        unsigned li; sceIoRead(fd, &li, 4); p->list = li;
        for (int k = 0; k < nwp; k++) { float w[3]; sceIoRead(fd, w, 12); if (k < MAX_WP) { p->wp[k][0] = w[0]; p->wp[k][1] = w[1]; p->wp[k][2] = w[2]; } }
        p->nwp = nwp < MAX_WP ? nwp : MAX_WP;
        p->x = p->wp[0][0]; p->y = p->wp[0][1]; p->z = p->wp[0][2]; p->cur = 0; p->dir = 1; p->active = !!all_active;
        p->pmodel = person_model(stage_id, p->type);
        p->ch = (p->type >= 43 && p->type <= 46) ? CH_POLICE : CH_PED0 + (p->type % N_PED);
        /* 08a814 copies the authored first waypoint, including height. */
        p->spawn_yaw=p->yaw;p->visible=1; /* wait for the first actual view test */
        asset_progress();
        s->count++;
    }
    sceIoClose(fd); return 0;
}
/* Rival / police squads (set +0x18 records): the common members stand at
   their record positions, turn toward the player, and run the source's
   wind-up / attack / recover controller around its hit-scan attack object. */
int npcs_load_rivals(Npcs *s, const char *path, const Collision *col)
{
    SceUID fd = sceIoOpen(path, PSP_O_RDONLY, 0777); if (fd < 0) return -1;
    char hdr[8]; sceIoRead(fd, hdr, 8); int n = *(int *)(hdr + 4);
    if (memcmp(hdr, "RIV1", 4) || n < 0 || n > 64) { sceIoClose(fd); return -2; }
    int total = 0; long pos0 = sceIoLseek(fd, 0, PSP_SEEK_CUR);
    for (int r = 0; r < n; r++) { unsigned v[2]; sceIoRead(fd, v, 8); total += v[1]; sceIoLseek(fd, v[1] * 20, PSP_SEEK_CUR); }
    Ped *np = memalign(16, (s->count + total) * sizeof(Ped)); if (!np) { sceIoClose(fd); return -3; }
    if (s->p) { memcpy(np, s->p, s->count * sizeof(Ped)); free(s->p); } s->p = np; s->rival_base = s->count;
    sceIoLseek(fd, pos0, PSP_SEEK_SET);
    for (int r = 0; r < n; r++) {
        unsigned v[2]; sceIoRead(fd, v, 8);
        for (unsigned k = 0; k < v[1]; k++) {
            float e[4]; unsigned pose; sceIoRead(fd, e, 16); sceIoRead(fd, &pose, 4);
            if (k == 0 && rival_has_anchor((int)v[0])) continue;
            if (s->count >= s->rival_base + total) continue;
            Ped *p = &s->p[s->count]; memset(p, 0, sizeof *p);
            p->type = v[0]; p->x = e[0]; p->y = ground_y(col, e[0], e[1], e[2]); p->z = e[2]; p->yaw = e[3]; p->nwp = 1; p->wp[0][0] = p->x; p->wp[0][1] = p->y; p->wp[0][2] = p->z;
            p->speed = 0.f; p->list = 1000 + r; p->active = 0; p->pmodel = -1; p->pose = (int)pose; p->ch = rival_model((int)v[0], pose);
            if(parked_police(p)){p->y=p->wp[0][1]=e[1];parked_police_matrix(p,(float[3]){0,p->yaw,0});}
            asset_progress();
            s->count++;
        }
    }
    sceIoClose(fd); return 0;
}
int npcs_load_groups(Npcs *s,const char *path,const Collision *col)
{
    FILE *f=fopen(path,"rb");if(!f)return -1;
    if(fseek(f,0,SEEK_END)){fclose(f);return -2;}
    long size=ftell(f);
    if(size<8 || size>1024*1024 || fseek(f,0,SEEK_SET)){fclose(f);return -2;}
    unsigned char *data=malloc((size_t)size);
    if(!data){fclose(f);return -3;}
    int complete=fread(data,1,(size_t)size,f)==(size_t)size;fclose(f);
    if(!complete || memcmp(data,"GRP1",4) || group_u32(data+4)>64){free(data);return -2;}
    unsigned records=group_u32(data+4),total=0,leaders=0;
    for(unsigned r=0;r<records;r++) {
        GroupRecord rec;
        if(group_record_read(data,(unsigned)size,(int)r,&rec)){free(data);return -2;}
        total+=rec.members;leaders+=rec.fallback;
    }
    /* Validate the entire bank before replacing any live NPC allocation. */
    if(!total && !leaders){free(data);s->rival_base=s->count;return 0;}
    if(s->count<0 || s->nsquads<0 || (unsigned)s->count+total>8192 || (unsigned)s->nsquads+leaders>1024){free(data);return -2;}
    NpcSquad *squads=calloc(s->nsquads+leaders,sizeof *squads);
    if(s->nsquads+leaders && !squads){free(data);return -3;}
    if(s->nsquads)memcpy(squads,s->squads,s->nsquads*sizeof *squads);
    Ped *np=memalign(16,((size_t)s->count+total+1)*sizeof *np);
    if(!np){free(squads);free(data);return -3;}
    if(s->count)memcpy(np,s->p,(size_t)s->count*sizeof *np);
    free(s->p);s->p=np;s->rival_base=s->count;
    free(s->squads);s->squads=squads;
    for(unsigned r=0;r<records;r++) {
        GroupRecord rec;group_record_read(data,(unsigned)size,(int)r,&rec);
        const unsigned char *q=rec.subs;
        for(unsigned sub=0;sub<rec.count;sub++) {
            unsigned type=group_u32(q),entries=group_u32(q+40);
            const unsigned char *ent=q+44;q=ent+entries*28;
            if(!rival_has_anchor((int)type))continue;
            NpcSquad *leader=s->squads+s->nsquads++;
            leader->record=(int)r;leader->type=(int)type;leader->trigger=(int)group_u32(ent-40);
            memcpy(leader->quad,ent-36,32);leader->first=s->count;leader->count=entries?entries-1:0;
            if(entries){memcpy(leader->pos,ent,12);memcpy(&leader->yaw,ent+16,4);}
            leader->face=leader->yaw+3.14159265359f; /* the anchor is made half a circle round as well */
            /* Each subrecord has its OWN non-rendered anchor at entry zero. */
            for(unsigned k=1;k<entries;k++) {
                const unsigned char *e=ent+k*28;float pos[3],yaw;
                memcpy(pos,e,12);memcpy(&yaw,e+16,4);
                Ped *p=&s->p[s->count++];memset(p,0,sizeof *p);
                p->type=(int)type;p->pose=(int)group_u32(e+24);
                p->squad=s->nsquads;
                /* 092844, 0af758, 0af348, 0aec38 and 0a1560 place a member
                   where its record says and never look for the floor: one
                   Benten paratrooper stands 36 above the nearest floor below
                   him, and the riot police a hair above the street. */
                p->x=pos[0];p->y=pos[1];p->z=pos[2];p->yaw=yaw;
                /* 0a1560: authored yaw +8000. */
                if(type==30)p->yaw+=3.14159265359f;
                /* 0926ae, 0af636, 0af168, 0aea96: a standing member is made
                   half a circle round from its authored angle as well. */
                else if(rival_is_common_member(p))p->yaw+=3.14159265359f;
                p->spawn_yaw=p->yaw;
                asset_progress();
                p->nwp=1;p->wp[0][0]=p->x;p->wp[0][1]=p->y;p->wp[0][2]=p->z;
                p->list=1000+(int)r;p->pmodel=-1;p->ch=rival_model((int)type,(unsigned)p->pose);
                if(parked_police(p)){float rotation[3];memcpy(rotation,e+12,12);p->y=p->wp[0][1]=pos[1];parked_police_matrix(p,rotation);}
            }
        }
    }
    free(data);return 0;
}
int npcs_active(const Npcs *s) { int n = 0; for (int i = 0; i < s->count; i++) n += s->p[i].active != 0; return n; }
void npcs_set_list(Npcs *s, int list, int on)
{
    /* The wave controller owns its five reusable actor slots. */
    if(list<0 || list>=2000)return;
    if(list<1000 || s->vehicle_collision)npcs_update_finish();
    for(int i=0;i<s->count;i++)if(s->p[i].list==list) {
        Ped *p=s->p+i;
        if(on && !p->active) {
            p->x=p->wp[0][0];p->y=p->wp[0][1];p->z=p->wp[0][2];p->cur=0;p->dir=1;
            if(p->list<2000)p->yaw=p->spawn_yaw;
            p->knocked=0;p->armed=0;p->anim=0;p->frame=0.f;p->ambient_clock=0;p->audio_depth=0;
            p->clip_last=p->clip_started=0;p->atk_left=0;p->atk_timer=0.f;
            if(p->list<1000){p->seen=0;p->visible=1;p->near=0;p->opacity=0;}
            else if(parked_police(p)){p->seen=p->visible=0;}
        }
        p->active=on;
    }
    if(s->vehicle_collision)s->vehicle_collision->dirty=1;
    npcs_vehicle_collision_sync(s);
}
int npcs_group_spawn(Npcs *s,int record,unsigned owner,unsigned *parent_flags)
{
    int found=0;
    for(int i=0;i<s->nsquads;i++)if(s->squads[i].record==record) {
        NpcSquad *q=s->squads+i;if(q->owner)return -1;found++;
    }
    npcs_set_list(s,1000+record,1);
    for(int i=0;i<s->nsquads;i++)if(s->squads[i].record==record) {
        NpcSquad *q=s->squads+i;q->owner=owner;q->parent_flags=parent_flags;
        q->leader=(EnemySquadLeader){0};q->clock=q->cursor=q->spacing=q->budget=q->command_phase=0;
        q->face=q->yaw+3.14159265359f; /* 09228c: the anchor starts on the angles it was made with */
        for(int j=0;j<q->count;j++) {
            Ped *p=s->p+q->first+j;p->group_owner=owner;p->combat_flags=0;
            p->seen=p->visible=0;p->gun=(EnemyGun){0};
        }
    }
    if(s->vehicle_collision)s->vehicle_collision->dirty=1;
    npcs_vehicle_collision_sync(s);
    return found;
}
void npcs_group_signal(Npcs *s,unsigned owner,int leave)
{for(int i=0;i<s->nsquads;i++)if(s->squads[i].owner==owner)s->squads[i].leader.flags|=leave?0x10:0x1000;}
void npcs_group_delete(Npcs *s,unsigned owner)
{
    if(s->vehicle_collision)npcs_update_finish();
    for(int i=0;i<s->nsquads;i++)if(s->squads[i].owner==owner) {
        NpcSquad *q=s->squads+i;q->owner=0;q->parent_flags=NULL;
        for(int j=0;j<q->count;j++){Ped *p=s->p+q->first+j;p->active=0;p->group_owner=0;}
    }
    if(s->vehicle_collision)s->vehicle_collision->dirty=1;
    npcs_vehicle_collision_sync(s);
}
int npcs_group_active(const Npcs *s,unsigned owner)
{int n=0;for(int i=0;i<s->nsquads;i++)n+=s->squads[i].owner==owner && !(s->squads[i].leader.flags&0x20);return n;}
/* 1043f8 on the port's radians: towards an angle by at most 1555 a tick. */
static float shooter_turn(float yaw,float target)
{
    const float full=6.28318530718f,cap=0x1555*(6.28318530718f/65536.f);
    float d=target-yaw;
    if(!isfinite(d))return yaw;
    while(d>3.14159265359f)d-=full;
    while(d<-3.14159265359f)d+=full;
    if(d>cap)d=cap;
    if(d<-cap)d=-cap;
    return yaw+d;
}
/* 093bc0 -> 06da4c: a member under orders turns to the player. */
static void shooter_face(Ped *p,float px,float pz)
{
    float dx=px-p->x,dz=pz-p->z;
    if(fabsf(dx)<.1f && fabsf(dz)<.1f)return; /* the source leaves the angles alone */
    p->yaw=shooter_turn(p->yaw,atan2f(dx,dz));
}
/* 092b70 and the clip routines of the four kinds: 092d34 or ae560 (0),
   093c70, ae744, aee18 or ae5b8 (1), 093cfc, ae7b8, aee8c or ae624 (2) and
   093ea8, ae910, aefe0 or ae6d8 (3). A clip that was just asked for is set
   up on that update and moves from the next one (0bdf30, a step of one). */
static void shooter_clip(Ped *p,const SquadAnim *a)
{
    if(p->anim!=p->clip_last){p->clip_last=p->anim;p->clip_started=0;}
    int clip=(unsigned)p->anim<4 ? p->anim:0;
    float frames=a->frames[clip]>0 ? (float)a->frames[clip]:1.f;
    if(!p->clip_started) {
        p->clip_started=1;p->frame=0.f;
        /* ae5b8: a paratrooper has no clip that raises the gun and is ready at once. */
        if(clip==1 && p->type==28)p->combat_flags|=0x40000u;
        return;
    }
    int repeats=clip==0 || (clip==1 && p->type==28),ended=0;
    p->frame+=1.f;
    if(repeats){if(p->frame>=frames)p->frame-=frames;}
    else if(p->frame>frames-1.f){p->frame=frames-1.f;ended=1;}
    if(!ended)return;
    if(clip==1)p->combat_flags|=0x40000u;
    else if(clip==2){if(!(p->combat_flags&2))p->anim=3;} /* the firing clip holds its end while under orders */
    else p->anim=0;
}
/* 092e38: one standing member. Its states, kept in `armed`, are 093728 (0),
   0937f4 (1), 09381c (2), 093878 or the riot officer's 0afa20 (3), 0938d4 or
   0afaac (4) and 093b70 (5); the clip follows through 092b70. The gun is up
   from the update the order arrives on, and the countdown to the first shot
   (+0xdc) runs with it held. */
static void shooter_tick(Npcs *s,Ped *p,const NpcSquad *q,const SquadAnim *aset,float px,float pz)
{
    GangCombat *c=s->combat;SquadPar par=squad_par(p);
    int firing=p->armed==4;
    switch(p->armed) {
    case 0:p->armed=1;p->anim=0;break;
    case 1:if(p->combat_flags&2){p->armed=3;p->anim=1;}break;
    case 2:
        if(p->combat_flags&2){p->armed=3;p->anim=1;}
        /* Between volleys a member looks where the squad's anchor looks. */
        if(q)p->yaw=shooter_turn(p->yaw,q->face);
        break;
    case 3:
        p->gun=(EnemyGun){0};p->atk_left=par.attacks;p->armed=4;
        if(p->type==27) {
            p->atk_timer=1.f;
            p->gun.first=c && c->random15 ? (int)((c->random15(c->context)*3u)/32768u):0;
        } else {p->atk_timer=(float)par.initial;p->gun.first=1;}
        shooter_face(p,px,pz);
        break;
    case 4: {
        float muzzle[3]={p->x,p->y+10.f,p->z};
        shooter_face(p,px,pz);
        p->atk_timer-=1.f;
        if(p->atk_timer>0.f) {
            /* 09391a: over the last ticks before the first shot a probe
               asks whether the shot would reach the player. */
            if(p->type==27 || p->atk_timer>(float)par.windup || !c)break;
            if(!(p->combat_flags&0x40000000u)) {
                if(c->shot)p->gun.probe=c->shot(c->context,muzzle,c->target,squad_sound_kind(p),2);
                p->combat_flags|=0x60000000u;
            } else if(p->combat_flags&0x20000000u) {
                int blocked=c->shot_result && c->shot_result(c->context,p->gun.probe)>0;
                if(!blocked && c->vulnerable)c->warning=1;
                else p->combat_flags&=~0x20000000u;
            }
            break;
        }
        /* Nothing leaves the gun before the clip that raises it has ended. */
        if(!(p->combat_flags&0x40000u))break;
        if(p->type==27) {
            /* 0afaac -> 07a2d0: three gas shells, the kinds in turn. The
               last one leaves the firing clip where it stands. */
            if(c && c->gas)c->gas(c->context,muzzle,p->gun.first);
            p->anim=2;
            if(--p->atk_left>0){p->clip_started=0;p->atk_timer=(float)par.interval;p->gun.first=(p->gun.first+1)%3;}
            else {p->combat_flags&=~0x80040002u;p->armed=5;p->atk_timer=0.f;}
            break;
        }
        /* 0939c4: every shot starts the firing clip again, and the first
           one of a volley misses on purpose. */
        p->anim=2;p->clip_started=0;
        if(c && c->shot)c->shot(c->context,muzzle,c->target,squad_sound_kind(p),p->gun.first==1 || !(p->combat_flags&0x20000000u) ? 0:1);
        p->gun.first=0;
        if(--p->atk_left>0)p->atk_timer=(float)par.interval;
        else {p->combat_flags&=~0xe0040002u;p->armed=5;p->atk_timer=0.f;}
        break;
    }
    case 5:
        /* An order that arrives while the gun comes down is lost. */
        p->combat_flags&=~2u;
        if(p->anim!=2 && p->anim!=3)p->armed=2;
        break;
    }
    /* 0938d4/093b70 retain the action-4 cue from the first shot
       through the final firing tick, then release it on recovery.
       096178 resolves an action through each actor's selector. */
    if(p->type!=27 && firing && !p->gun.first && c && c->gun_sound) {
        int report=p->type==29?0x30008:p->type==28?0x7000d:0xb;
        float a[3]={p->x,p->y,p->z};
        p->gun.audio_token=c->gun_sound(c->context,p->gun.audio_token,report,a);
    }
    shooter_clip(p,aset);
}
static int squad_triangle(float x,float z,const float *a,const float *b,const float *c)
{
    float ab=(a[0]-x)*(b[1]-z)-(a[1]-z)*(b[0]-x);
    float bc=(b[0]-x)*(c[1]-z)-(b[1]-z)*(c[0]-x);
    float ca=(c[0]-x)*(a[1]-z)-(c[1]-z)*(a[0]-x);
    return (ab<=0 && bc<=0 && ca<=0)||(ab>=0 && bc>=0 && ca>=0);
}
static int squad_trigger(NpcSquad *q,float x,float z)
{
    int forced=!!(q->leader.flags&0x1000);q->leader.flags&=~0x1000u;
    if(q->trigger==5) {
        /* 06ef84 lays the local quad out with the anchor's place and the
           angle the anchor has now (+0x7c). That angle is the one 092514
           turns: once the squad is at it, the area points at the player, and
           it stays where it last pointed when the squad stands down. */
        float dx=x-q->pos[0],dz=z-q->pos[2],si=sinf(q->face),co=cosf(q->face);
        x=dx*co-dz*si;z=dx*si+dz*co;
    }
    int accepted=forced || ((q->trigger==0 || q->trigger==5) &&
        (squad_triangle(x,z,q->quad,q->quad+2,q->quad+4)||squad_triangle(x,z,q->quad+6,q->quad+2,q->quad+4)));
    if(accepted && q->parent_flags)*q->parent_flags|=1;
    return accepted;
}
static void squads_tick(Npcs *s,float px,float pz)
{
    for(int i=0;i<s->nsquads;i++) {
        NpcSquad *q=s->squads+i;if(!q->owner || (q->leader.flags&0x20))continue;
        int ready=0,linked=0,remaining=0;
        for(int j=0;j<q->count;j++) {
            Ped *p=s->p+q->first+j;
            /* 092328 tests the member list's hidden bit, not whether the
               camera has seen it. Parked vehicles are separate children
               (092594), so a vehicle-only leader has an empty member list. */
            if(!parked_police(p)){linked++;ready|=p->seen;}
            /* 092fb4/0933ac retire on departure only after leaving view.
               Keep visible actors until then; never infer death from shots. */
            if((q->leader.flags&0x10) && (!p->seen || !p->visible) && p->active) {
                p->active=0;if(s->vehicle_collision)s->vehicle_collision->dirty=1;
            }
            remaining+=p->active;
        }
        /* 092204 puts the leader in state 5 while the group leaves and in
           state 3 while it is at it, whatever state it was in. */
        int trigger=0,state=q->leader.state;
        if(state<5 && (q->leader.flags&0x10))state=5;
        else if(state<5 && (q->leader.flags&2))state=3;
        if(state==3) {
            /* 092514: the anchor turns to the player at once. */
            float dx=px-q->pos[0],dz=pz-q->pos[2];
            if(!(fabsf(dx)<.1f && fabsf(dz)<.1f))q->face=atan2f(dx,dz);
        }
        if(state==2 || state==3)trigger=squad_trigger(q,px,pz);
        enemy_squad_leader_tick(&q->leader,trigger,s->police_attack,s->on_graph,ready || !linked,remaining);
        if(q->leader.flags&0x20) {
            for(int j=0;j<q->count;j++)s->p[q->first+j].active=0;
            if(s->vehicle_collision)s->vehicle_collision->dirty=1;
            continue;
        }
        /* 0741c8: the squad's orders, with the block its creator hands the
           task. A volley goes on only while the player is within the block's
           reach of the anchor (100; tanks 400), and off the route graphs
           only for the riot police (0744e6: kinds 8, 10, 24 and 27).
           The list through which one squad of a kind holds the others back
           (2c5848) has 23 entries and these kinds start at 26: 070a38 stores
           an empty list for them, so two squads of a kind fire together. */
        static const SquadOrdersPar orders_par[5]={{120,2,3},{150,6,5},{120,0,5},{120,0,5},{90,9,5}};
        if(q->type<26 || q->type>30 || q->count>32)continue; /* GRP1 validates at most 32 source entries. */
        const SquadOrdersPar *par=orders_par+(q->type-26);
        TankOrders orders={q->clock,q->cursor,q->spacing,q->budget,q->command_phase};
        unsigned members[32];int entry[32],n=0;
        for(int j=0;j<q->count;j++) {
            Ped *p=s->p+q->first+j;
            if(q->type==30){entry[n]=j;members[n++]=p->combat_flags;}
            else if(p->active && rival_is_common_member(p)) {
                /* 092fb4 sets 40 the first time the member is out of view. */
                entry[n]=j;members[n++]=(p->combat_flags&~0x40u)|(p->seen ? 0x40u:0);
            }
        }
        if(!n)continue; /* 092726: a squad without members has no orders task */
        float dx=px-q->pos[0],dz=pz-q->pos[2],reach=q->type==30 ? 400.f:100.f;
        unsigned flags=q->leader.flags;
        int said=squad_orders_tick(&orders,par,&flags,members,n,0,s->police_attack,
            (s->on_graph || q->type==27) && !(dx*dx+dz*dz>reach*reach));
        q->leader.flags=flags;
        for(int k=0;k<n;k++) {
            Ped *p=s->p+q->first+entry[k];
            if(q->type==30)p->combat_flags=members[k];
            else p->combat_flags|=members[k]&0x80000002u;
        }
        /* 074378 / 07446a -> 096178(kind 27, event 2 or 3) -> 079af8: Ready
           at the command, Fire at every volley. These are squad commands,
           not one voice per gas projectile. */
        if(q->type==27 && said && s->combat && s->combat->sound)
            s->combat->sound(s->combat->context,said==1 ? 0x10006:0x10007,q->pos);
        q->clock=orders.clock;q->cursor=orders.cursor;q->spacing=orders.delay;
        q->budget=orders.left;q->command_phase=orders.state;
    }
}

#include "npc_pedestrian.inc"
void npcs_audio_view(Npcs *s,const float view[16])
{
    if(!s || !view)return;
    npcs_update_finish();
    pedestrian_job.nticks=0;pedestrian_job.mode=2;memcpy(pedestrian_job.view,view,64);pedestrian_run(s);
}
void npcs_view_begin(Npcs *s,const float view[16],int fov,float aspect)
{
    if(!s || !view)return;
    pedestrian_ticks_end(1);
    NpcVisibility v=npc_visibility_params(fov,player_fsca_sin);
    s->vehicle_cone_tan=v.cone_tan;
    s->vehicle_cone_inverse_cos=v.cone_inverse_cos;
    npc_visibility_aspect(&v,aspect);
    pedestrian_begin_view(s,view,v);
    for(int i=0;i<s->count;i++) {
        Ped *p=s->p+i;if(!p->active)continue;
        if(p->list>=2000) {
            /* 0dca38 submits the reporting kind's detailed root. */
            p->view_mode=1;p->view_alpha=1.f;
        } else if(p->list>=1000) {
            /* 092fb4 / 0933ac formation members: every parameter record
               reads 100/300/600 (detailed, low model, linear fade). The tank
               (0a243c) is a 500-unit cut; parked vehicles use their model
               bounds in npcs_render. */
            if(parked_police(p))continue;
            /* Types 26/27/29 with pose 0 are officers, not their parked
               vehicle alternatives. Only the tank uses a hard cut here. */
            int tank=p->type==30;
            float x=p->x,y=p->y+(tank ? 13.6167002f:8.68270016f),z=p->z;
            if(tank){x+=.831f*sinf(p->yaw);z+=.831f*cosf(p->yaw);}
            float near=tank ? 500.f:100.f,fade=tank ? 500.f:300.f,far=tank ? 500.f:600.f;
            float depth=-(view[8]*x+view[9]*y+view[10]*z+view[11]);
            int mode=source_fade_class(depth,near,fade,far),shown=mode!=0;
            /* 0a20fc: a tank's own test reaches farther than the port draws
               it. Out there it still counts as in view: a hidden one stays
               hidden and a leaving one stays. */
            if(tank && !mode && isfinite(depth) && !(depth>TANK_VIEW_FAR))mode=3;
            if(mode) {
                float vx=(view[0]*x+view[1]*y+view[2]*z+view[3])*v.x_scale;
                float vy=view[4]*x+view[5]*y+view[6]*z+view[7];
                float radius=tank ? 39.f:8.f;
                float reach=depth*s->vehicle_cone_tan+radius/s->vehicle_cone_inverse_cos;
                if(depth < -radius || reach<0.f || vx*vx+vy*vy>reach*reach)mode=0;
            }
            p->view_mode=(unsigned char)mode;
            float alpha=shown ? source_fade_opacity(mode,depth,fade,far):0.f;
            p->view_alpha=mode && alpha>0.f ? alpha:-1.f;
            continue;
        }
    }
}
/* The draw only reads people: a batch the ME has not finished stays with
   it (pedestrian_join). The next update collects it before changing them. */
void npcs_view_finish(void){pedestrian_ticks_end(0);pedestrian_join(1);}
void npcs_view(Npcs *s,const float view[16],int fov,float aspect)
{npcs_view_begin(s,view,fov,aspect);pedestrian_ticks_end(0);pedestrian_finish();}

static int g_tick;
/* Event 0x21 selects a lineup by its authored list and the current pursuit segment. */
int npcs_load_waves(Npcs *s,const char *path,const Collision *col)
{
    (void)col; /* Waves use authored world positions, including height. */
    FILE *f=fopen(path,"rb");
    if(!f)return -1;
    char magic[4];
    unsigned lists,used=0;
    int result=-2;
    NpcWaveLineup *rows=NULL;
    if(fread(magic,4,1,f)!=1 || fread(&lists,4,1,f)!=1 || lists>16)goto done;
    unsigned slots=!memcmp(magic,"WAV2",4) ? 5:!memcmp(magic,"WAV1",4) ? 4:0;
    if(!slots || fseek(f,0,SEEK_END))goto done;
    long length=ftell(f),header=8+4*(long)lists,stride=16*slots+4;
    if(length<header || (length-header)%stride || fseek(f,8,SEEK_SET))goto done;
    long records=(length-header)/stride;
    if(records>256)goto done;
    unsigned capacity=(unsigned)records;
    if(capacity && !(rows=calloc(capacity,sizeof *rows))){result=-3;goto done;}
    for(unsigned list=0;list<lists;list++) {
        unsigned n;
        if(fread(&n,4,1,f)!=1 || n>16 || n>capacity-used)goto done;
        for(unsigned segment=0;segment<n;segment++) {
            NpcWaveLineup *row=rows+used++;
            row->list=2000+(int)list;
            row->segment=(int)segment;
            row->positions=(int)slots;
            if(fread(row->point,16,slots,f)!=slots || fread(&row->duration,4,1,f)!=1)goto done;
        }
    }
    if(used!=capacity || s->wave_lineups)goto done;
    if(used) {
        /* The wave task owns at most five live actors, independent of the number of segments. */
        Ped *np=memalign(16,(s->count+5)*sizeof *np);
        if(!np){result=-3;goto done;}
        if(s->count)memcpy(np,s->p,s->count*sizeof *np);
        free(s->p);
        s->p=np;
        s->wave_first=s->count;
        s->count+=5;
        memset(np+s->wave_first,0,5*sizeof *np);
        for(int i=s->wave_first;i<s->count;i++) {
            np[i].list=2000;
            np[i].ch=np[i].pmodel=-1;
        }
        s->wave_lineups=rows;
        s->wave_count=(int)used;
        rows=NULL;
    }
    result=0;
done:
    free(rows);
    fclose(f);
    return result;
}
void npcs_wave(Npcs *s,int list,int segment,int kind,int model,int count,const Chars *actors)
{
    /* Original 0dc7f0 wave idle table converted to local roster clip indices. */
    static const signed char idle[]={39,3,2,5,-1,7,4,4,15,2,18,-1,-1,9,-1,9,-1,2,-1,-1,-1,-1,-1,7,15,2};
    if(count<=0 || (unsigned)kind>=sizeof idle || !actors || !actors->h ||
       (unsigned)model>=actors->h->n_chars || !actors->chars[model].nbones)return;
    const NpcWaveLineup *row=NULL;
    for(int i=0;i<s->wave_count;i++) {
        if(s->wave_lineups[i].list==list && s->wave_lineups[i].segment==segment) {
            row=s->wave_lineups+i;
            break;
        }
    }
    if(!row)return;
    int motion=idle[kind];
    unsigned frames=0;
    const JgcChar *ch=actors->chars+model;
    if(motion>=0 && (unsigned)motion<ch->nmotions)frames=actors->motions[ch->motion0+motion].nframes;
    else motion=-1;
    for(int i=0;i<5;i++) {
        Ped *p=s->p+s->wave_first+i;
        unsigned random=frames && s->combat && s->combat->random15 ? s->combat->random15(s->combat->context):0;
        p->active=i<count && i<row->positions;
        if(!p->active)continue;
        const float *pt=row->point[i];p->x=pt[0];p->y=pt[1];p->z=pt[2];p->yaw=pt[3];
        p->type=44;p->list=list;p->near=1;p->ch=model;p->pmodel=-1;p->anim=motion;
        p->frame=(float)((frames*random)>>15);p->view_alpha=1.f;p->view_mode=1;
        p->atk_timer=(float)row->duration;
    }
}
/* Tanks, 0a1824: the solid of 1b61b8 and the body of 1b61b4, prepared as
   tank_solid.bin. A mission without tanks loads nothing. */
int npcs_load_tank_solids(Npcs *s,Collision *world,int moving)
{
    tank_solids_free(s->tank_solids);s->tank_solids=NULL;
    int parked=0;for(int i=0;i<s->nsquads;i++)parked+=s->squads[i].type==30;
    if(!parked && !moving)return 0;
    s->tank_solids=tank_solids_load(world,NULL);
    return s->tank_solids ? 0:-4;
}
const TankSolidShape *npcs_tank_shape(const Npcs *s){return s->tank_solids ? &s->tank_solids->shape:NULL;}
/* 0a2ff4: a moving tank that has stopped beside the player wants its solid. */
void npcs_tank_solid_ask(Npcs *s,unsigned member,const float place[3],float yaw,int aim)
{tank_solids_ask(s->tank_solids,0x10000u+member,place,yaw,aim,1);}
/* 0a1f28: a parked tank registers its solid on every update once it has
   been let out (flag 100, which its first view rejection clears), however
   far the player is. The port poses the turret anew only while the player
   is within 0a2ff4's posing distance; a parked tank does not aim at a
   player nearer than 150, so a tank the player can touch is never posed
   again. The moving tanks' requests of the last update are carried out
   here too: nothing else reads the level's surfaces at this point. */
static void npcs_tank_solids_sync(Npcs *s,float px,float py,float pz)
{
    TankSolids *t=s->tank_solids;if(!t)return;
    for(int i=0;i<s->nsquads;i++) {
        const NpcSquad *q=s->squads+i;if(q->type!=30)continue;
        for(int j=0;j<q->count;j++) {
            const Ped *p=s->p+q->first+j;if(!p->active || !p->seen)continue;
            float place[3]={p->x,p->y,p->z},dx=px-p->x,dy=py-p->y,dz=pz-p->z;
            tank_solids_ask(t,(unsigned)(q->first+j),place,p->yaw,p->tank.aim,
                dx*dx+dy*dy+dz*dz<TANK_SOLID_NEAR*TANK_SOLID_NEAR);
        }
    }
    tank_solids_apply(t);
}
void npcs_update_begin(Npcs *s, const Collision *col, float dt, float px, float py, float pz, float pspeed)
{
    npcs_occlusion_finish();pedestrian_finish();
    unsigned audio_ticks=0;
    if(isfinite(dt) && dt>0){s->audio_accumulator+=dt;while(s->audio_accumulator>=1.f/30.f){s->audio_accumulator-=1.f/30.f;audio_ticks++;}}
    g_tick++; int police_attack = s->police_attack; s->hits = 0; s->px = px; s->pz = pz;
    squads_tick(s,px,pz);
    npcs_vehicle_collision_sync(s);
    npcs_tank_solids_sync(s,px,py,pz);
    /* Publish street inputs after audio ownership updates. The ME advances
       streets while this thread runs the independent encounter controllers. */
    int sounds=0;
    for(int i=0;i<s->count;i++) {
        Ped *p=s->p+i;
        if(p->list<1000 && p->sound && s->sound_event) {
            pedestrian_sound_open(s,&sounds);
            s->sound_event(s->sound_context,p,p->active?NPC_SOUND_UPDATE:NPC_SOUND_DELETE);
        }
    }
    if(sounds)s->sound_batch(s->sound_context,0);
    pedestrian_tick_collect(s,col,dt,px,pz,pspeed,(unsigned)g_tick);
    pedestrian_job.nticks=0;pedestrian_job.mode=0;pedestrian_job.collision=col;pedestrian_job.dt=dt;
    pedestrian_job.px=px;pedestrian_job.pz=pz;pedestrian_job.speed=pspeed;
    pedestrian_job.audio_ticks=audio_ticks;pedestrian_job.tick=(unsigned)g_tick;
    pedestrian_job.sound_enabled=s->sound_event!=NULL;pedestrian_start(s);
    for (int i = 0; i < s->count; i++) {
        Ped *p = &s->p[i];
        if(p->list>=1000 && p->sound && s->sound_event)s->sound_event(s->sound_context,p,p->active?NPC_SOUND_UPDATE:NPC_SOUND_DELETE);
        if (!p->active) continue;
        if (p->list >= 2000) {   /* wave lineup: shown for the record's duration */
            p->atk_timer -= dt * 30.f; if (p->atk_timer < 0.f) p->active = 0; p->frame += dt * 30.f; p->near = 1; continue;
        }
        if (p->list >= 1000) {
            if(parked_police(p)) {
                /* 093260 advances only the stationary beacon motion.
                   No pedestrian turning, ground snap or suspension loop. */
                p->near=1;
                if(p->type!=29)p->frame=fmodf(p->frame+dt*30.f,p->pose==1 ? 10.f:9.f);
                continue;
            }
            /* Shared formation-member controller: main states 3/4/5 are
               FUN_8c093878/0938d4/093b70 and animation substates 0..3 are
               FUN_8c092d34/093c70/093cfc/093ea8.  The countdown continues
               while attack/recovery clips play, exactly as in state 4. */
            float ddx = px - p->x, ddz = pz - p->z, d2 = ddx * ddx + ddz * ddz; p->near = 1;
            if(p->type==30) {
                NpcSquad *q=p->squad>0 && p->squad<=s->nsquads?s->squads+p->squad-1:NULL;
                int yaw=(int)(p->yaw*(65536.f/6.28318530718f));
                int target=(int)(atan2f(ddx,ddz)*(65536.f/6.28318530718f));
                if(police_attack)p->combat_flags&=~2u;
                int fire=enemy_tank_tick(&p->tank,&p->combat_flags,
                    q && (q->leader.flags&2) && !police_attack,sqrtf(d2),target,&yaw,&p->anim,&p->frame);
                p->yaw=yaw*(6.28318530718f/65536.f);
                if(fire && s->combat && s->combat->tank_shell) {
                    float pos[3]={p->x,p->y,p->z};
                    s->combat->tank_shell(s->combat->context,pos,p->yaw,p->frame,p->tank.aim);
                }
                p->frame+=dt*30.f;continue;
            }
            const SquadAnim *aset=rival_is_common_member(p) ? squad_anim(p):0;
            if(!aset){p->frame+=dt*30.f;continue;}
            shooter_tick(s,p,p->squad>0 && p->squad<=s->nsquads ? s->squads+p->squad-1:NULL,aset,px,pz);
            continue;
        }
    }
}
void npcs_update_finish(void){npcs_occlusion_finish();pedestrian_ticks_end(0);pedestrian_finish();}
void npcs_ticks_begin(Npcs *s,unsigned steps)
{npcs_update_finish();pedestrian_ticks_begin(s,steps);}
void npcs_ticks_end(void){pedestrian_ticks_end(1);}
void npcs_update(Npcs *s,const Collision *col,float dt,float px,float py,float pz,float pspeed)
{npcs_update_begin(s,col,dt,px,py,pz,pspeed);npcs_update_finish();}

void npcs_prepare_detail(Npcs *s,Chars *actors,Chars *people)
{
    for(int i=0;i<s->count;i++) {
        const Ped *p=s->p+i;
        if(p->pmodel>=0 && people && people->base)chars_prepare_lod(people,p->pmodel);
        else if(p->ch>=0 && p->ch<=25 && foot_bank(p)<0)chars_prepare_lod(actors,p->ch);
    }
}
static Npcs *pedestrian_early_owner;
static const Ped *pedestrian_early_people;
static const Chars *pedestrian_early_bank;
static unsigned char pedestrian_early_mask[(MAX_PED+7)/8];
static void npcs_render(Npcs *s, Chars *actors, Chars *people,int prepare,const float view[16],float focal)
{
    for (int i = 0; i < s->count; i++) {
        if(!prepare && pedestrian_early_owner==s && i<MAX_PED &&
           (pedestrian_early_mask[i>>3]&(1u<<(i&7))))continue;
        Ped *p = &s->p[i];
        if(parked_police(p)) {
            if(prepare)continue;
            Chars *bank=&s->police_vehicles;
            int model;
            if(p->type==29) {
                model=parked_benz_model(s,p,view);
                if(model<0 || !chars_actor_visible(bank,model,p->parked.matrix))continue;
            } else {
                model=p->pose==1 ? 0:1;
                p->visible=p->active && p->near && bank->h && chars_actor_visible(bank,model,p->parked.matrix);
                if(view) {
                    /* 0936ac: stationary beacon vehicles stop at 500 (0c9d50). */
                    float depth=-(view[8]*p->parked.matrix[3]+view[9]*p->parked.matrix[7]+view[10]*p->parked.matrix[11]+view[11]);
                    if(depth>500.f)p->visible=0;
                }
                if(p->active && !p->visible)parked_police_rejected(s,p);
            }
            /* This bank contains only the stationary clips selected by
               0929bc and the matching source car/van/beacon texture lists. */
            if(p->visible && p->seen){
                CHAR_WORK_BEGIN(work);
                chars_draw_vehicle(bank,model,p->parked.matrix,p->type==29?-1:0,p->frame);
                CHAR_WORK_END(CHAR_WORK_OTHER,work);
            }
            continue;
        }
        if(!prepare && p->squad && p->active) {
            p->visible=p->view_mode!=0;
            /* 092fb4 / 0a20fc clear initial hidden bit 100 on REJECTION.
               S3M02 records 12..15 use off-map members to gate arrivals;
               waiting for them to be visible deadlocks both escalations. */
            if(!p->visible)p->seen=1;
        }
        if (!p->active || !p->near) continue;
        if(p->squad && !p->seen)continue;
        if(p->list>=1000 && !(ped_view_alpha(p)>0.f))continue; /* beyond the 06dd7c gate */
        int foot=foot_bank(p);
        if(foot>=0) {
            Chars *bank=s->foot_models+foot;int tier=p->view_mode==1 ? 0:1;
            if(!bank->h)continue;
            int motion=(unsigned)p->anim<4 ? p->anim:0;
            float frame=p->frame;
            const SquadAnim *aset=squad_anim(p);
            if(motion==1 && frame>=aset->frames[1])frame=aset->frames[1]-1.f;
            if(prepare)chars_pose_prefetch(bank,tier,motion,frame);
            else chars_draw_one_faded(bank,tier,p->x,p->y,p->z,p->yaw,motion,frame,ped_view_alpha(p));
            continue;
        }
        if(p->list>=2000) {
            if(prepare)chars_pose_prefetch(actors,p->ch,p->anim,p->frame);
            else chars_draw_one(actors,p->ch,p->x,p->y,p->z,p->yaw,p->anim,p->frame);
            continue;
        }
        if(p->list<1000 && p->pmodel>=0 && pedestrian_hidden(s,people,i)) {
            if(prepare)NPC_OCC_ADD(prepare_skipped,1);else NPC_OCC_ADD(draw_skipped,1);
            continue;
        }
        if(prepare && p->pmodel>=0 && people && chars_ped_me_supported(people))continue;
        if(prepare) {
            float co=cosf(p->yaw),si=sinf(p->yaw);
            float root[16]={co,0,si,p->x,0,1,0,p->y,-si,0,co,p->z,0,0,0,1};
            const Chars *bank=p->pmodel>=0 && people && people->base ? people:actors;
            int ci=bank==people ? p->pmodel:chars_source_lod_model(actors,p->ch,p->list>=1000 ? p->view_mode:1);
            if(!bank || !bank->h || ci<0 || !chars_actor_visible(bank,ci,root))continue;
        }
        if (p->pmodel >= 0 && people && people->base) {
            if(!prepare) {
                CharPedestrianAnimation animation={p->route,p->type,p->flags,p->knock_motion,p->knocked};
                CHAR_WORK_BEGIN(work);
                int queued=chars_draw_street_me(p,people,p->pmodel,p->x,p->y,p->z,p->yaw,p->frame,p->opacity,&animation,view,focal);
                CHAR_WORK_END(CHAR_WORK_PEDESTRIANS,work);
                if(queued)continue;
            }
            int motion = route_motion(p->route); float frame = p->frame;
            if (p->type == 43 || p->type == 44) {
                /* The source's compact street actors use normal[22] while
                   standing and special[4] for the collision reaction. */
                motion = p->knocked > 0.f ? 1 : 0;
                frame = p->knocked > 0.f ? 120.f - p->knocked : p->frame;
            } else if (p->knocked > 0.f) {
                float elapsed = 120.f - p->knocked;
                if (elapsed < 16.f) { motion = p->knock_motion; frame = elapsed; }
                else if (p->type == 45) { motion = 22; frame = elapsed - 16.f; }
                else if (p->type == 46) { motion = 23; frame = elapsed - 16.f; }
                else if (p->flags && elapsed < 43.f) { motion = 26; frame = elapsed - 16.f; }
                else { motion = 9; frame = elapsed - (p->flags ? 43.f : 16.f); }
            }
            if(prepare){chars_pose_prefetch(people,p->pmodel,motion,frame);continue;}
            CHAR_WORK_BEGIN(work);
            chars_draw_pedestrian(people,p->pmodel,p->x,p->y,p->z,p->yaw,motion,frame,p->opacity,view,focal);
            CHAR_WORK_END(CHAR_WORK_PEDESTRIANS,work);
        } else {
            int motion = 0; float frame = p->frame;
            const SquadAnim *aset = squad_anim(p);
            if (p->ch < 0) continue;   /* source alternate object not yet represented by a character bank */
            if (aset && rival_is_common_member(p)) {
                int state = p->anim;
                if (state < 0 || state > 3) state = 0;
                motion = aset->motion[state];
                /* FUN_8c0bdf30 mode 1 reports completion and leaves the
                   wind-up on its terminal pose while state 4 counts down. */
                if (state == 1 && frame >= aset->frames[1]) frame = aset->frames[1] - 1.f;
            } else if (p->ch <= 15 || (p->ch >= 22 && p->ch <= 25)) {
                motion = player_anim(0);
            }
            int draw_model=chars_source_lod_model(actors,p->ch,p->list>=1000 ? p->view_mode:1);
            if(prepare){if(p->type!=30)chars_pose_prefetch(actors,draw_model,motion,frame);continue;}
            CHAR_WORK_BEGIN(work);
            if(p->type==30 && actors->base && (unsigned)p->ch<actors->h->n_chars) {
                const JgcChar *ch=actors->chars+p->ch;CharPose pose[64];
                float co=cosf(p->yaw),si=sinf(p->yaw);
                float root[16]={co,0,si,p->x,0,1,0,p->y,-si,0,co,p->z,0,0,0,1};
                if(ch->nbones>=3 && ch->nbones<=64 && chars_actor_visible(actors,p->ch,root)) {
                    for(unsigned b=0;b<ch->nbones;b++)chars_sample_pose(actors,ch,ch->motion0+(p->anim==7?0:18),frame,b,pose+b);
                    enemy_tank_turret(pose[ENEMY_TANK_TURRET].ang,&pose[ENEMY_TANK_TURRET].ev,p->tank.aim);chars_draw_one_pose(actors,p->ch,root,pose,-1,0,0);
                }
            } else if(p->ch<=25){
                int skater=p->ch<=15 || p->ch>=22;
                CharSkaterScope shading;
                if(skater)shading=chars_skater_begin(p);
                chars_draw_npc(actors,draw_model,p->x,p->y,p->z,p->yaw,motion,frame,ped_view_alpha(p),view,focal);
                if(skater)chars_skater_end(shading);
            }
            else chars_draw_one_faded(actors,draw_model,p->x,p->y,p->z,p->yaw,motion,frame,ped_view_alpha(p));
            CHAR_WORK_END(CHAR_WORK_OTHER,work);
        }
    }
}
/* This callback runs inside the render math scope: scalar geometry only,
   with no GU/GUM calls, VFPU use or per-actor clock reads. */
static int pedestrian_posed_hidden(void *context,const float center[3],const float extent[3])
{
    return stage_actor_occluded((const Stage *)context,center,extent);
}
static void pedestrian_render_query(Npcs *s,Chars *people)
{
    int ready=pedestrian_occlusion_enabled==NPC_OCCLUSION_CONSERVATIVE && s->occlusion_people==s->p &&
        s->occlusion_bank==people && s->occlusion_count==s->count && stage_actor_occluders(s->occlusion_stage)>0;
    chars_ped_occlusion_query(ready ? pedestrian_posed_hidden:NULL,(void *)s->occlusion_stage);
}
void npcs_prepare_street_draw(Npcs *s,Chars *people,const float view[16],float focal)
{
    npcs_view_finish();pedestrian_early_owner=NULL;
    if(!s || !people || !chars_ped_me_supported(people))return;
    memset(pedestrian_early_mask,0,sizeof pedestrian_early_mask);
    pedestrian_early_owner=s;pedestrian_early_people=s->p;pedestrian_early_bank=people;
    pedestrian_render_query(s,people);chars_ped_me_early_begin();
    for(int i=0;i<s->count && i<MAX_PED;i++) {
        const Ped *p=s->p+i;
        if(!p->active || !p->near || p->list>=1000 || p->pmodel<0 ||
           (p->squad && !p->seen) || pedestrian_hidden(s,people,i))continue;
        CharPedestrianAnimation animation={p->route,p->type,p->flags,p->knock_motion,p->knocked};
        CHAR_WORK_BEGIN(work);
        int queued=chars_draw_street_me(p,people,p->pmodel,p->x,p->y,p->z,p->yaw,p->frame,p->opacity,&animation,view,focal);
        CHAR_WORK_END(CHAR_WORK_PEDESTRIANS,work);
        if(queued)pedestrian_early_mask[i>>3]|=(unsigned char)(1u<<(i&7));
    }
    chars_ped_me_kick();chars_ped_occlusion_query(NULL,NULL);
}
void npcs_draw(Npcs *s,Chars *actors,Chars *people,const float view[16],float focal)
{
    npcs_view_finish();pedestrian_render_query(s,people);
    chars_actor_scope_begin(people);
    if(pedestrian_early_owner==s && pedestrian_early_people==s->p && pedestrian_early_bank==people)chars_ped_me_continue();
    else {pedestrian_early_owner=NULL;chars_ped_me_begin();}
    npcs_render(s,actors,people,0,view,focal);
    chars_ped_me_kick();
    chars_actor_scope_end();
    chars_ped_occlusion_query(NULL,NULL);s->occlusion_count=0;pedestrian_early_owner=NULL;
}
void npcs_prepare_poses(Npcs *s,Chars *actors,Chars *people){npcs_render(s,actors,people,1,NULL,0);}
void npcs_free(Npcs *s) {
    npcs_occlusion_finish();npcs_view_finish();if(pedestrian_early_owner==s)pedestrian_early_owner=NULL;
    npcs_update_finish();npc_vehicle_collision_free(s->vehicle_collision);tank_solids_free(s->tank_solids);
    if(s->sound_event)for(int i=0;i<s->count;i++)if(s->p[i].sound)s->sound_event(s->sound_context,s->p+i,NPC_SOUND_DELETE);
    for(unsigned i=0;i<3;i++)chars_free(s->foot_models+i);
    free(s->wave_lineups);chars_free(&s->police_vehicles);free(s->squads);if (s->p) free(s->p); memset(s, 0, sizeof *s);
}
