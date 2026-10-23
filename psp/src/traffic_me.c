#include "traffic_me.h"
#include "fps_profile.h"
#include <string.h>
#include <math.h>
#ifdef __PSP__
#include <pspkernel.h>
#include "me_queue.h"
#endif
static TrafficMeJob job;
static unsigned ticket,header_bytes,clock_at_begin,ready,ahead,stale_results;
static PathWorld *owner;
static int clean;
typedef char TrafficBudget[(sizeof job+256<=TRAFFIC_ME_WORK_BYTES)?1:-1];
#ifdef __PSP__
static int traffic_chunk(int unused){(void)unused;return traffic_job_step(&job);}
#endif
static unsigned now(void)
{
#if defined(__PSP__) && JGR_FPS_LOGGING
    return sceKernelGetSystemTimeLow();
#else
    return 0;
#endif
}
static unsigned rounded(unsigned bytes){return (bytes+63u)&~63u;}
static int matches(const PathWorld *w);
static void cancel(void)
{
#ifdef __PSP__
    if(ticket)me_queue_cancel(ticket);
#endif
}
static int poll(void)
{
    if(!ticket)return ready;
#ifdef __PSP__
    unsigned chunks,ticks,maximum;
    int result=me_queue_poll(ticket,&chunks,&ticks,&maximum);
    if(result<0)return -1; /* no output/cache ownership while pending */
    sceKernelDcacheInvalidateRange(&job,header_bytes);
    if(result && !job.failed) {
        if(job.nvertices)sceKernelDcacheInvalidateRange(job.vertices,rounded(job.nvertices*12));
        if(job.ntri)sceKernelDcacheInvalidateRange(job.triangles,rounded(job.ntri*sizeof(ColTri)));
    }
#else
    while(!traffic_job_step(&job)){};
    int result=1;
#endif
    ticket=0;ready=result && !job.failed;
    if(!ready)owner=NULL;
    return ready;
}
void traffic_me_service(void){poll();}
void traffic_me_forget(PathWorld *w)
{
    if(owner!=w)return;
#ifdef __PSP__
    if(ticket) {
        unsigned chunks,ticks,maximum;cancel();
        /* Only resource teardown/error cleanup fences borrowed banks. */
        while(me_queue_wait(ticket,&chunks,&ticks,&maximum)<0)sceKernelDelayThread(50);
        sceKernelDcacheInvalidateRange(&job,header_bytes);
    }
#endif
    ticket=ready=ahead=stale_results=0;owner=NULL;
}
void traffic_me_discard(TrafficMeTick *t)
{
    if(t->submitted)traffic_me_forget(t->world);
    t->submitted=0;
}
static void start(PathWorld *w,const float player[3],int prepare_ahead)
{
    if(!w || !w->bank || w->error || !w->defer_bodies || w->integrated || ticket || !w->count || w->count>PATHWORLD_CAPACITY)return;
    for(int k=0;k<3;k++)if(!isfinite(player[k]))return;
    /* Admission bounds each collision chunk, including strip validation. */
    for(unsigned i=0;i<w->count;i++) {
        const PathInstance *p=w->slots+w->order[i];
        if(p->nvertices>TRAFFIC_ME_MESH_LIMIT || p->ntri>TRAFFIC_ME_MESH_LIMIT)return;
        if(p->ntri) {
            unsigned mesh=scene_word(&w->source,p->node[0]+4);
            if((scene_word(&w->source,mesh+8)>>16)>TRAFFIC_ME_MESH_LIMIT)return;
        }
    }
    job.source=&w->source;job.grips=w->grips;job.count=w->count;
    job.image=w->source.image;job.length=w->source.length;job.base=w->source.base;job.pages=w->source.pages;
    job.index=job.phase=job.context_motion=job.failed=job.nvertices=job.ntri=0;job.context_frame=0;
    memcpy(job.player,player,12);
    /* A 40-unit preparation margin reduces misses after ordinary movement.
       It is NOT a safety bound: teleports and faster movement are handled
       by exact current-player tests and per-object detail completion. */
    job.radius2=prepare_ahead ? 22500.f:12100.f;
    for(unsigned i=0;i<w->count;i++) {
        const PathInstance *p=w->slots+w->order[i];TrafficMeObject *o=job.objects+i;
        *o=(TrafficMeObject){.task=p->task,.motion=p->motion,.node={p->node[0],p->node[1]},
            .slip_source=p->slip_source,.nvertices=p->nvertices,.ntri=p->ntri,.body_valid=p->body_valid};
    }
    header_bytes=traffic_job_header_bytes(w->count);clock_at_begin=w->clock;
#ifdef __PSP__
    sceKernelDcacheWritebackInvalidateRange(&job,clean ? header_bytes:sizeof job);clean=1;
    ticket=me_queue_begin(traffic_chunk,0);
#else
    (void)clean;(void)rounded;ticket=1;
#endif
    ready=0;ahead=prepare_ahead;owner=ticket ? w:NULL;
}
TrafficMeTick traffic_me_begin(PathWorld *w,const float player[3],const float camera[3])
{
    TrafficMeTick t={.world=w};memcpy(t.player,player,12);memcpy(t.camera,camera,12);
    poll();
    if(owner==w && ready && !matches(w)){ready=0;owner=NULL;t.invalidated++;}
    if(owner && owner!=w){cancel();if(!ticket){ready=0;owner=NULL;}}
    if(w && !ticket && !ready)start(w,player,0);
    t.submitted=owner==w && (ticket || ready);t.ahead=t.submitted && ahead;return t;
}
void traffic_me_prefetch(PathWorld *w,const float player[3])
{
    poll();
    if(!w)return;
    if(ticket)return; /* cancellation/reset must acknowledge before reuse */
    if(owner==w && ready && matches(w))return;
    if(ready){stale_results++;ready=0;owner=NULL;}
    start(w,player,1);
}
static int matches(const PathWorld *w)
{
    if(w->clock!=clock_at_begin || w->count!=job.count || w->grips!=job.grips ||
       !w->defer_bodies || w->integrated || w->source.image!=job.image ||
       w->source.length!=job.length || w->source.base!=job.base || w->source.pages!=job.pages)return 0;
    for(unsigned i=0;i<w->count;i++) {
        const PathInstance *p=w->slots+w->order[i];const TrafficMeObject *o=job.objects+i;
        if(!p->active || memcmp(&p->task,&o->task,sizeof p->task) || p->motion!=o->motion ||
           p->node[0]!=o->node[0] || p->node[1]!=o->node[1] || p->slip_source!=o->slip_source ||
           p->nvertices!=o->nvertices || p->ntri!=o->ntri || (unsigned)p->body_valid!=o->body_valid)return 0;
    }
    return 1;
}
static int commit(PathWorld *w,const float player[3],const float camera[3],unsigned *detail_fallbacks)
{
    w->clock++;
    for(unsigned i=0;i<job.count;i++) {
        const TrafficMeObject *o=job.objects+i;
        PathInstance *p=(PathInstance *)pathworld_find(w,o->task.handle);if(!p)continue;
        PathObjectInput in={0};memcpy(in.player,player,12);
        memcpy(in.position,o->position,12);memcpy(in.rotation,o->rotation,12);
        if(w->sound_input)w->sound_input(w->context,p,&in);else in.sound_blocked=1;
        unsigned old_sound=p->task.sound,events=pathobject_tick(&p->task,&in);
        if(events&PATH_DELETE) {
            if((events&PATH_SOUND_DELETE) && old_sound && w->sound_output)w->sound_output(w->context,p,PATH_SOUND_DELETE,old_sound);
            pathworld_control(w,p->task.handle,0xa);continue;
        }
        if(events&PATH_INTEGRATE) {
            float distance=traffic_distance2(p->task.pos,player);int near=distance<12100.f;
            unsigned detail_miss=0;
            if(p->body_valid) {
                p->body_old_frame=p->body_frame;p->body_frame=p->task.frame;p->body_old_animated=p->steps!=0;
                memcpy(p->body_coarse,o->coarse,sizeof p->body_coarse);p->body_dirty=1;
            }
            if(near && p->ntri) {
                unsigned next=p->buffer^1;
                if(o->surface_ready) {
                    memcpy(p->vertices,job.vertices+o->vertex*3,p->nvertices*12);
                    memcpy(p->geometry[next],job.triangles+o->triangle,p->ntri*sizeof(ColTri));
                } else {
                    /* Scratch exhaustion or movement beyond the preparation
                       margin affects this mesh only; root/bounds stay on ME. */
                    detail_miss=1;
                    if(pathcoll_sample(&w->source,p->node[0],p->motion,p->task.frame,p->vertices,p->nvertices,NULL)!=(int)p->nvertices ||
                       pathcoll_surfaces(&w->source,p->node[0],p->vertices,p->nvertices,p->geometry[next],p->ntri)!=(int)p->ntri)return w->error=-5;
                }
                if(w->collision) {
                    if(p->surface) {
                        if(!col_surface_publish(w->collision,p->surface,p->geometry[next],p->geometry[p->buffer],p->ntri))return w->error=-6;
                    } else {
                        p->surface=col_surface_add(w->collision,p->geometry[next],p->geometry[p->buffer],p->ntri);
                        if(!p->surface)return w->error=-6;
                    }
                }
                p->buffer=next;
            } else if(p->surface){col_surface_remove(w->collision,p->surface);p->surface=0;}
            p->near_surface=near;p->near_model=traffic_distance2(p->task.pos,camera)<90000.f;
            p->close_draw=distance<2500.f;p->steps++;
            if(w->grips && p->slip_source && near) {
                memcpy(p->grip_previous,p->grip_matrix,sizeof p->grip_matrix);
                if(o->grip_valid)memcpy(p->grip_matrix,o->grip,sizeof p->grip_matrix);
                else {traffic_job_grip(w->grips,&p->task,p->grip_matrix);detail_miss=1;}
                if(!p->grip_valid)memcpy(p->grip_previous,p->grip_matrix,sizeof p->grip_matrix);
                p->grip_valid=1;
            } else p->grip_valid=0;
            *detail_fallbacks+=detail_miss;
        }
        if(w->sound_output)w->sound_output(w->context,p,events&(PATH_SOUND_CREATE|PATH_SOUND_DELETE|PATH_SOUND_POSITION),
            events&PATH_SOUND_DELETE ? old_sound:(unsigned)p->task.sound);
    }
    return 0;
}
int traffic_me_finish(TrafficMeTick *t)
{
    PathWorld *w=t->world;if(!w)return 0;
    unsigned started=now(),handoff=0,details=0,late=0;int use=0;
    if(t->submitted && owner==w) {
        int result=poll();handoff=now()-started;
        if(result<0){late=1;cancel();}
        else if(result && matches(w))use=1;
        else if(result)t->invalidated++;
    }
    for(int k=0;k<3;k++)if(!isfinite(t->player[k]) || !isfinite(t->camera[k]))use=0;
    if(!ticket){ready=0;owner=NULL;}
    t->submitted=0; /* cleanup must not retire the NEXT request */
    int error=use ? (w->error ? w->error:commit(w,t->player,t->camera,&details)):
        pathworld_tick(w,t->player,t->camera);
    if(w->count || use)fps_profile_traffic(handoff,use,!use,details,late,use && t->ahead,t->invalidated+stale_results);
    stale_results=0;
    /* Next-tick numerical inputs are now known. Sound and proximity tests
       remain authoritative at consumption, after player motion/camera changes.
       This also overlaps the intervening player physics on catch-up ticks. */
    if(!error)traffic_me_prefetch(w,t->player);
    return error;
}
