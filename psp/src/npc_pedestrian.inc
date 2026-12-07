/* Street people only. Encounter members, police and waves retain their own
   controllers. Input Ped/waypoints stay immutable until this batch joins. */
#include "pedestrian_me.h"
#include "collision_read.h"
#include "pedestrian_memory.h"
typedef struct {
    float x,y,z,yaw,frame,knocked,opacity,audio_depth;
    int cur,dir,seen,visible,near,knock_motion,ambient_reference;
    uint32_t ambient_clock;unsigned reaction,ambient,index;
} PedestrianResult;
#define PED_TICK_BATCH_MAX 4u
typedef struct {float dt,px,pz,speed;unsigned tick;} PedestrianTick;
static struct {
    Npcs *owner;const Collision *collision;unsigned count;float travel;
    PedestrianTick ticks[PED_TICK_BATCH_MAX];unsigned char mask[(MAX_PED+7)/8];
} pedestrian_ticks;
static unsigned pedestrian_tick_totals[5]; /* batches, ticks, people-ticks, dependent CPU ticks, flushes */
static int pedestrian_tick_selected(unsigned i)
{return i<MAX_PED && (pedestrian_ticks.mask[i>>3]&(1u<<(i&7)));}
static void pedestrian_ticks_end(int submit);
static void pedestrian_tick_collect(Npcs *,const Collision *,float,float,float,float,unsigned);
typedef struct {
    const Ped *people;const Collision *collision;
    unsigned count,next,tick,audio_ticks,mode,ground_pending,sound_enabled;
    float dt,px,pz,speed,view[16];NpcVisibility visibility;
    ColReadGround ground;
    unsigned nticks,subtick;PedestrianTick ticks[PED_TICK_BATCH_MAX];
    PedestrianResult result[MAX_PED];
} __attribute__((aligned(64))) PedestrianJob;
static PedestrianJob pedestrian_job,pedestrian_replay_job,pedestrian_tail;
static Npcs *pedestrian_tail_owner;
/* Camera inputs arrive after movement has started. A separate descriptor
   avoids editing live ME cache lines; FIFO order supplies the new positions. */
typedef struct {
    PedestrianJob *input;
    unsigned count,next;
    float view[16];NpcVisibility visibility;
} __attribute__((aligned(64))) PedestrianViewJob;
static PedestrianViewJob pedestrian_view_job,pedestrian_replay_view;
static Npcs *pedestrian_owner;
static unsigned pedestrian_scan;
static int pedestrian_async,pedestrian_view_requested,pedestrian_view_async;
static int pedestrian_deferred_for_draw;
static unsigned pedestrian_batch_counts[4]; /* logic jobs/people, view jobs/people */
typedef char PedLogicBudget[(sizeof pedestrian_job+sizeof pedestrian_replay_job+sizeof pedestrian_tail+sizeof pedestrian_ticks+sizeof pedestrian_tick_totals+sizeof pedestrian_view_job+sizeof pedestrian_replay_view+64<=PED_LOGIC_WORK_BYTES)?1:-1];
static void pedestrian_result(const Ped *p,PedestrianResult *r)
{
    *r=(PedestrianResult){.x=p->x,.y=p->y,.z=p->z,.yaw=p->yaw,.frame=p->frame,.knocked=p->knocked,
        .opacity=p->opacity,.audio_depth=p->audio_depth,.cur=p->cur,.dir=p->dir,.seen=p->seen,
        .visible=p->visible,.near=p->near,.knock_motion=p->knock_motion,
        .ambient_reference=p->ambient_reference,.ambient_clock=p->ambient_clock,.index=r->index};
}
static void pedestrian_ambient(const PedestrianJob *j,const Ped *p,PedestrianResult *r)
{
    if(!j->sound_enabled || (unsigned)p->type>=76 || (unsigned)p->route>=25)return;
    unsigned state=r->knocked>0 ? 6:p->nwp==1 ? 3:2;
    for(unsigned tick=0;tick<j->audio_ticks;tick++)
        r->ambient+=source_npc_ambient(&r->ambient_clock,p->type,state,p->audio_depth,
            !!p->sound,NPC_AUDIO_TYPES+p->type,NPC_AUDIO_ROUTES+p->route,&r->ambient_reference);
}
static void pedestrian_visibility(PedestrianResult *r,const float v[16],const NpcVisibility *visibility)
{
    float y=r->y+8.5f;
    float cx=v[0]*r->x+v[1]*y+v[2]*r->z+v[3],cy=v[4]*r->x+v[5]*y+v[6]*r->z+v[7];
    float depth=-(v[8]*r->x+v[9]*y+v[10]*r->z+v[11]);
    r->audio_depth=depth;r->visible=npc_visibility_class(visibility,cx,cy,depth);
    r->opacity=npc_visibility_opacity(visibility,r->visible,depth);
    r->near=r->seen && r->visible && r->opacity>0.f;
}
static int pedestrian_view_step(void *arg)
{
    PedestrianViewJob *j=arg;
    for(unsigned work=0;work<16 && j->next<j->count;work++,j->next++)
        pedestrian_visibility(j->input->result+j->next,j->view,&j->visibility);
    return j->next==j->count;
}
static int pedestrian_next(PedestrianJob *j)
{
    if(j->nticks && ++j->subtick<j->nticks)return 0;
    j->subtick=0;j->next++;return j->next==j->count;
}
static int pedestrian_step_one(void *arg)
{
    PedestrianJob *j=arg;
    if(j->next==j->count)return 1;
    PedestrianResult *r=j->result+j->next;const Ped *p=j->people+r->index;
    const PedestrianTick *t=j->nticks ? j->ticks+j->subtick:NULL;
    float dt=t ? t->dt:j->dt,px=t ? t->px:j->px,pz=t ? t->pz:j->pz,speed=t ? t->speed:j->speed;
    unsigned tick=t ? t->tick:j->tick;
    if(j->ground_pending) {
        if(!col_read_ground_step(&j->ground))return 0;
        r->y=j->ground.height;r->frame+=dt*30.f;pedestrian_ambient(j,p,r);
        j->ground_pending=0;return pedestrian_next(j);
    }
    if(!j->subtick)pedestrian_result(p,r);
    if(j->mode) {
        const float *v=j->view;float y=p->y+8.5f;
        if(j->mode==2){r->audio_depth=-(float)((double)v[8]*p->x+(double)v[9]*y+(double)v[10]*p->z+v[11]);goto done;}
        pedestrian_visibility(r,v,&j->visibility);goto done;
    }
    if(!r->seen){if(!r->visible)r->seen=1;goto done;}
    if(r->knocked>0) {r->knocked-=dt*30.f;r->frame+=dt*30.f;if(r->knocked<=0)r->knocked=0;goto done;}
    float dx=r->x-px,dz=r->z-pz;
    if(r->visible && speed>0 && dx*dx+dz*dz<144.f) {
        int side=(-dx)*cosf(r->yaw)-(-dz)*sinf(r->yaw)<0.f;
        r->knock_motion=(p->type==43 || p->type==44) ? 1:p->type==45 ? 27+side:p->type==46 ? 29+side:24+side;
        r->knocked=120.f;r->frame=0;r->reaction=1;goto done;
    }
    if(p->nwp<2){r->frame+=dt*30.f;pedestrian_ambient(j,p,r);goto done;}
    if(!r->visible)goto done;
    int next=r->cur+r->dir;
    if(next>=p->nwp || next<0){r->dir=-r->dir;next=r->cur+r->dir;}
    dx=p->wp[next][0]-r->x;dz=p->wp[next][2]-r->z;
    float distance=sqrtf(dx*dx+dz*dz),step=p->speed*30.f*dt;
    if(distance<=step){r->x=p->wp[next][0];r->z=p->wp[next][2];r->cur=next;}
    else {r->x+=dx/distance*step;r->z+=dz/distance*step;r->yaw=atan2f(dx,dz);}
    if(!((r->index+tick)&7)) {
        col_read_ground_begin(&j->ground,j->collision,r->x,r->y,r->z);j->ground_pending=1;return 0;
    }
    r->frame+=dt*30.f;pedestrian_ambient(j,p,r);
done:
    return pedestrian_next(j);
}
static int pedestrian_step(void *arg)
{
    PedestrianJob *j=arg;
    for(unsigned work=0,limit=j->mode ? 16u:8u;work<limit;work++) {
        unsigned ground=j->ground_pending;int done=pedestrian_step_one(j);
        if(done || ground || j->ground_pending)return done;
    }
    return 0;
}
static void pedestrian_queue_view(void)
{
    PedestrianViewJob *v=&pedestrian_view_job;
    v->input=&pedestrian_job;v->count=pedestrian_job.count;v->next=0;
    pedestrian_batch_counts[2]++;pedestrian_batch_counts[3]+=v->count;
    pedestrian_replay_view=*v;pedestrian_replay_view.input=&pedestrian_replay_job;
    pedestrian_view_async=pedestrian_async && pedestrian_me_chain(pedestrian_view_step,v,sizeof *v);
}
static int pedestrian_batch(void)
{
    PedestrianJob *j=&pedestrian_job;Npcs *s=pedestrian_owner;
    j->people=s->p;j->count=j->next=j->ground_pending=j->subtick=0;
    /* Compact descriptors, never actor state: inactive records and encounter
       tails consume no ME chunks or extra dispatches. Keep the original
       index for the staggered ground query and the ordered commit. */
    while(pedestrian_scan<(unsigned)s->count && j->count<MAX_PED) {
        unsigned i=pedestrian_scan++;const Ped *p=s->p+i;
        if(p->active && p->list<1000 && !(pedestrian_ticks.owner==s && pedestrian_tick_selected(i)))j->result[j->count++].index=i;
    }
    if(!j->count)return 0;
    unsigned profile=j->mode ? 2:0;
    pedestrian_batch_counts[profile]++;pedestrian_batch_counts[profile+1]+=j->count;
    /* The unused tail shares no ownership with another job. Publish whole
       cache lines covering the header and compacted results only. */
    size_t bytes=(offsetof(PedestrianJob,result)+j->count*sizeof j->result[0]+63u)&~(size_t)63u;
    memcpy(&pedestrian_replay_job,j,bytes); /* immutable replay descriptor, before publication */
    pedestrian_async=!pedestrian_ticks.owner && pedestrian_me_begin(pedestrian_step,j,bytes);
    if(pedestrian_ticks.owner)pedestrian_tick_totals[3]+=j->count;
    if(pedestrian_view_requested)pedestrian_queue_view();
    return 1;
}
static void pedestrian_start(Npcs *s)
{
    pedestrian_owner=s;pedestrian_scan=0;pedestrian_view_requested=pedestrian_view_async=0;
    if(!pedestrian_batch())pedestrian_owner=NULL;
}
/* Opens the owner's sound bracket before the first event of a run. A
   crowd's ambient clocks fire together; the bracket lets the mixer
   set up only the voices still playing when the run ends. */
static void pedestrian_sound_open(Npcs *s,int *open)
{if(!*open && s->sound_batch){s->sound_batch(s->sound_context,1);*open=1;}}
static void pedestrian_commit(Npcs *s,const PedestrianJob *j,int have_view)
{
    int sounds=0;
    for(unsigned i=0;i<j->count;i++) {
        const PedestrianResult *r=j->result+i;
        Ped *p=s->p+r->index;
        if(j->mode){
            p->audio_depth=r->audio_depth;
            if(j->mode==1){p->visible=r->visible;p->opacity=r->opacity;p->near=r->near;}
            continue;
        }
        p->x=r->x;p->y=r->y;p->z=r->z;p->yaw=r->yaw;p->frame=r->frame;p->knocked=r->knocked;
        p->cur=r->cur;p->dir=r->dir;p->seen=r->seen;p->knock_motion=r->knock_motion;
        p->ambient_clock=r->ambient_clock;p->ambient_reference=r->ambient_reference;
        if(s->sound_event) {
            if(r->reaction || (r->ambient && !p->sound))pedestrian_sound_open(s,&sounds);
            if(r->reaction)s->sound_event(s->sound_context,p,NPC_SOUND_REACTION);
            /* The mixer may refuse a voice. Keep the ME's unowned
               clock/retry count until a request actually gets one.
               Ordinary clocks advance even while owned; special
               person 44 freezes at zero after its successful cue. */
            for(unsigned event=0;event<r->ambient && !p->sound;event++)
                s->sound_event(s->sound_context,p,NPC_SOUND_AMBIENT);
            if(r->ambient && p->sound && p->type==44)p->ambient_clock=0;
        }
        /* Sound requests see the movement result and PREVIOUS view, as
           in the synchronous update-then-view path. Apply view last. */
        if(have_view) {
            p->audio_depth=r->audio_depth;p->visible=r->visible;p->opacity=r->opacity;p->near=r->near;
        }
    }
    if(sounds)s->sound_batch(s->sound_context,0);
}
/* A batch still running on the ME is never done again on the CPU (on the
   PSP that cost up to 5 ms of the draw). The draw may hold it: the people
   keep the previous tick on screen and the job runs on. Any other caller
   changes its inputs next, so it waits for the ME and commits the same
   results one frame later. Only a batch the ME never ran, or one a reset
   fenced off, is replayed. */
static void pedestrian_join(int hold)
{
    /* Occlusion, pose preparation and drawing must see one position per
       pedestrian. Once a draw uses the previous tick, leave the new tick
       pending until the next update or view begins. */
    if(hold && pedestrian_deferred_for_draw)return;
    pedestrian_deferred_for_draw=0;
    if(pedestrian_tail_owner) {
        pedestrian_commit(pedestrian_tail_owner,&pedestrian_tail,pedestrian_view_requested);
        pedestrian_tail_owner=NULL;
    }
    while(pedestrian_owner) {
        Npcs *s=pedestrian_owner;PedestrianJob *j=&pedestrian_job;
        int status=pedestrian_async ? pedestrian_me_poll():0;
        if(status<0) {
            /* Every result and descriptor still belongs to the ME. */
            if(hold){pedestrian_deferred_for_draw=1;return;}
            status=pedestrian_me_finish();
        }
        int complete=status==1;
        if(!complete) {
            j=&pedestrian_replay_job;j->next=j->ground_pending=j->subtick=0;
            while(!pedestrian_step(j)){}
            if(pedestrian_view_requested) {
                pedestrian_replay_view.next=0;while(!pedestrian_view_step(&pedestrian_replay_view)){}
            }
        } else if(pedestrian_view_requested && !pedestrian_view_async) {
            pedestrian_view_job.next=0;while(!pedestrian_view_step(&pedestrian_view_job)){}
        }
        pedestrian_async=0;
        pedestrian_view_async=0;
        pedestrian_commit(s,j,pedestrian_view_requested);
        if(!pedestrian_batch())pedestrian_owner=NULL;
    }
    pedestrian_view_requested=0;pedestrian_job.nticks=0;
}
static void pedestrian_finish(void){pedestrian_join(0);}
static void pedestrian_begin_view(Npcs *s,const float view[16],NpcVisibility visibility)
{
    if(pedestrian_owner==s && !pedestrian_job.mode && !pedestrian_view_requested) {
        pedestrian_view_job.visibility=visibility;memcpy(pedestrian_view_job.view,view,64);
        pedestrian_view_requested=1;
        if(pedestrian_tail_owner) {
            PedestrianViewJob tail={.input=&pedestrian_tail,.count=pedestrian_tail.count,.visibility=visibility};
            memcpy(tail.view,view,64);while(!pedestrian_view_step(&tail)){}
        }
        pedestrian_queue_view();return;
    }
    pedestrian_finish();
    pedestrian_job.nticks=0;pedestrian_job.mode=1;pedestrian_job.visibility=visibility;memcpy(pedestrian_job.view,view,64);
    pedestrian_start(s);
}
static void pedestrian_run(Npcs *s){pedestrian_start(s);pedestrian_finish();}
void npcs_me_profile(unsigned out[4])
{memcpy(out,pedestrian_batch_counts,sizeof pedestrian_batch_counts);memset(pedestrian_batch_counts,0,sizeof pedestrian_batch_counts);}

#include "npc_pedestrian_ticks.inc"
