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
typedef struct {
    const Ped *people;const Collision *collision;
    unsigned count,next,tick,audio_ticks,mode,ground_pending,sound_enabled;
    float dt,px,pz,speed,view[16];NpcVisibility visibility;
    ColReadGround ground;
    PedestrianResult result[MAX_PED];
} __attribute__((aligned(64))) PedestrianJob;
static PedestrianJob pedestrian_job;
/* Camera inputs arrive after movement has started. A separate descriptor
   avoids editing live ME cache lines; FIFO order supplies the new positions. */
typedef struct {
    PedestrianJob *input;
    unsigned count,next;
    float view[16];NpcVisibility visibility;
} __attribute__((aligned(64))) PedestrianViewJob;
static PedestrianViewJob pedestrian_view_job;
static Npcs *pedestrian_owner;
static unsigned pedestrian_scan;
static int pedestrian_async,pedestrian_view_requested,pedestrian_view_async;
static unsigned pedestrian_batch_counts[4]; /* logic jobs/people, view jobs/people */
typedef char PedLogicBudget[(sizeof pedestrian_job+sizeof pedestrian_view_job+64<=PED_LOGIC_WORK_BYTES)?1:-1];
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
static int pedestrian_step_one(void *arg)
{
    PedestrianJob *j=arg;
    if(j->next==j->count)return 1;
    PedestrianResult *r=j->result+j->next;const Ped *p=j->people+r->index;
    if(j->ground_pending) {
        if(!col_read_ground_step(&j->ground))return 0;
        r->y=j->ground.height;r->frame+=j->dt*30.f;pedestrian_ambient(j,p,r);
        j->ground_pending=0;j->next++;return j->next==j->count;
    }
    pedestrian_result(p,r);
    if(j->mode) {
        const float *v=j->view;float y=p->y+8.5f;
        if(j->mode==2){r->audio_depth=-(float)((double)v[8]*p->x+(double)v[9]*y+(double)v[10]*p->z+v[11]);goto done;}
        pedestrian_visibility(r,v,&j->visibility);goto done;
    }
    if(!p->seen){if(!p->visible)r->seen=1;goto done;}
    if(p->knocked>0) {r->knocked-=j->dt*30.f;r->frame+=j->dt*30.f;if(r->knocked<=0)r->knocked=0;goto done;}
    float dx=p->x-j->px,dz=p->z-j->pz;
    if(p->visible && j->speed>0 && dx*dx+dz*dz<144.f) {
        int side=(-dx)*cosf(p->yaw)-(-dz)*sinf(p->yaw)<0.f;
        r->knock_motion=(p->type==43 || p->type==44) ? 1:p->type==45 ? 27+side:p->type==46 ? 29+side:24+side;
        r->knocked=120.f;r->frame=0;r->reaction=1;goto done;
    }
    if(p->nwp<2){r->frame+=j->dt*30.f;pedestrian_ambient(j,p,r);goto done;}
    if(!p->visible)goto done;
    int next=p->cur+p->dir;
    if(next>=p->nwp || next<0){r->dir=-p->dir;next=p->cur+r->dir;}
    dx=p->wp[next][0]-p->x;dz=p->wp[next][2]-p->z;
    float distance=sqrtf(dx*dx+dz*dz),step=p->speed*30.f*j->dt;
    if(distance<=step){r->x=p->wp[next][0];r->z=p->wp[next][2];r->cur=next;}
    else {r->x+=dx/distance*step;r->z+=dz/distance*step;r->yaw=atan2f(dx,dz);}
    if(!((r->index+j->tick)&7)) {
        col_read_ground_begin(&j->ground,j->collision,r->x,r->y,r->z);j->ground_pending=1;return 0;
    }
    r->frame+=j->dt*30.f;pedestrian_ambient(j,p,r);
done:
    j->next++;return j->next==j->count;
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
    pedestrian_view_async=pedestrian_async && pedestrian_me_chain(pedestrian_view_step,v,sizeof *v);
}
static int pedestrian_batch(void)
{
    PedestrianJob *j=&pedestrian_job;Npcs *s=pedestrian_owner;
    j->people=s->p;j->count=j->next=j->ground_pending=0;
    /* Compact descriptors, never actor state: inactive records and encounter
       tails consume no ME chunks or extra dispatches. Keep the original
       index for the staggered ground query and the ordered commit. */
    while(pedestrian_scan<(unsigned)s->count && j->count<MAX_PED) {
        unsigned i=pedestrian_scan++;const Ped *p=s->p+i;
        if(p->active && p->list<1000)j->result[j->count++].index=i;
    }
    if(!j->count)return 0;
    unsigned profile=j->mode ? 2:0;
    pedestrian_batch_counts[profile]++;pedestrian_batch_counts[profile+1]+=j->count;
    /* The unused tail shares no ownership with another job. Publish whole
       cache lines covering the header and compacted results only. */
    size_t bytes=(offsetof(PedestrianJob,result)+j->count*sizeof j->result[0]+63u)&~(size_t)63u;
    pedestrian_async=pedestrian_me_begin(pedestrian_step,j,bytes);
    if(pedestrian_view_requested)pedestrian_queue_view();
    return 1;
}
static void pedestrian_start(Npcs *s)
{
    pedestrian_owner=s;pedestrian_scan=0;pedestrian_view_requested=pedestrian_view_async=0;
    if(!pedestrian_batch())pedestrian_owner=NULL;
}
static void pedestrian_finish(void)
{
    PedestrianJob *j=&pedestrian_job;
    while(pedestrian_owner) {
        Npcs *s=pedestrian_owner;
        int complete=pedestrian_async && pedestrian_me_finish();
        if(!complete) {
            j->next=j->ground_pending=0;while(!pedestrian_step(j)){}
        }
        pedestrian_async=0;
        if(pedestrian_view_requested && (!complete || !pedestrian_view_async)) {
            pedestrian_view_job.next=0;while(!pedestrian_view_step(&pedestrian_view_job)){}
        }
        pedestrian_view_async=0;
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
            if(pedestrian_view_requested) {
                p->audio_depth=r->audio_depth;p->visible=r->visible;p->opacity=r->opacity;p->near=r->near;
            }
        }
        if(!pedestrian_batch())pedestrian_owner=NULL;
    }
    pedestrian_view_requested=0;
}
static void pedestrian_begin_view(Npcs *s,const float view[16],NpcVisibility visibility)
{
    if(pedestrian_owner==s && !pedestrian_job.mode && !pedestrian_view_requested) {
        pedestrian_view_job.visibility=visibility;memcpy(pedestrian_view_job.view,view,64);
        pedestrian_view_requested=1;pedestrian_queue_view();return;
    }
    pedestrian_finish();
    pedestrian_job.mode=1;pedestrian_job.visibility=visibility;memcpy(pedestrian_job.view,view,64);
    pedestrian_start(s);
}
static void pedestrian_run(Npcs *s){pedestrian_start(s);pedestrian_finish();}
void npcs_me_profile(unsigned out[4])
{memcpy(out,pedestrian_batch_counts,sizeof pedestrian_batch_counts);memset(pedestrian_batch_counts,0,sizeof pedestrian_batch_counts);}
