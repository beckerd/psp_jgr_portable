#include "shadow_frame.h"
#include "shadow_city_job.h"
#include "me_queue.h"
#include "shadow_buffer.h"
#include <pspkernel.h>
#include <stddef.h>
#include <stdlib.h>

typedef struct {
    unsigned phase,actor,city_done,actor_done,source_group,continuation;
    ShadowCityJob city;
    ShadowActorJob actor_job;
    ShadowPacketBuilder packet;
} ShadowFrameWork;
typedef struct {
    ShadowFrameInput in;
    ShadowFrameWork work __attribute__((aligned(64)));
    ShadowFramePackets out __attribute__((aligned(64)));
} ShadowFrame;
static ShadowFrame *frame;
static LevelShadow *owner,*allocation_failed;
static LevelShadow retired;
static unsigned ticket,expected,trimming;
static ShadowFrameStats stats;
static unsigned cache_bytes(unsigned n){return (n+63u)&~63u;}
/* Inputs occupy their own cache lines and are read-only on the ME. An actor
   can have up to 64 bones but ordinary skaters publish only their used keys. */
static void publish_input(void *address,unsigned bytes)
{
    uintptr_t start=(uintptr_t)address;
    unsigned offset=start&63u;
    sceKernelDcacheWritebackRange((void *)(start-offset),cache_bytes(offset+bytes));
}

static void capture(void *context,const float (*v)[3],unsigned nv,const uint16_t *ix,unsigned ni)
{
    ShadowFrame *f=context;
    ShadowFrameWork *w=&f->work;
    shadow_packet_source(&w->packet,&f->out,w->phase==2,w->source_group,w->continuation,v,nv,ix,ni);
}
static int prepare_chunk(ShadowFrame *f)
{
    ShadowFrameInput *in=&f->in;
    ShadowFrameWork *w=&f->work;
    if(!w->phase) {
        shadow_packet_begin(&w->packet,&f->out,in->projection);
        w->city.placement=w->city.index=w->actor=w->actor_done=w->city_done=w->actor_job.phase=0;
        w->phase=1;
    }
    if(f->out.overflow)return 1;
    if(w->packet.count) {
        shadow_packet_step(&w->packet,&f->out);
        return f->out.overflow!=0;
    }
    if(w->phase==1) {
        if(!w->city_done) {
            w->source_group=w->city.placement;
            w->continuation=w->city.index!=0;
            w->city_done=shadow_city_job_step(&w->city,&in->assets,&in->visibility,in->view,in->planes,capture,f);
            return 0;
        }
        w->phase=2;
    }
    if(w->actor_done) {
        w->actor++;
        w->actor_job.phase=w->actor_done=0;
    }
    if(w->actor>=in->actors)return 1;
    w->source_group=SHADOW_CITY_MAX_PLACEMENTS+w->actor;
    w->continuation=0;
    int result=shadow_actor_job_step(&w->actor_job,&in->assets,&in->actor[w->actor],in->view,in->projection,capture,f);
    if(result<0){f->out.overflow=1;return 1;}
    w->actor_done=(unsigned)result;
    return 0;
}
static int shadow_frame_step(int argument)
{
    return prepare_chunk((ShadowFrame *)(uintptr_t)(unsigned)argument);
}
void shadow_frame_publish_assets(const LevelShadow *s)
{
    if(!s->city || !s->player)return;
    /* Only immutable allocations are borrowed by the ME. Animator, stage
       and level pointers are never retained. Publish once on level load. */
    sceKernelDcacheWritebackRange(s->city_image,s->city->size);
    sceKernelDcacheWritebackRange(s->player_image,s->player->size);
    if(s->proxy)sceKernelDcacheWritebackRange(s->proxy,s->proxy->bytes);
    else if(s->topology) {
        unsigned nodes=s->player->nodes;
        unsigned triangles=s->topology[nodes-1].first+s->topology[nodes-1].count;
        sceKernelDcacheWritebackRange(s->topology,nodes*sizeof *s->topology);
        if(triangles) {
            sceKernelDcacheWritebackRange(s->triangles,triangles*sizeof *s->triangles);
            sceKernelDcacheWritebackRange(s->normals,triangles*sizeof *s->normals);
        }
    }
}
static void free_frame(void)
{
    free(frame);frame=NULL;owner=NULL;trimming=0;
    level_shadow_free(&retired);
}
static void poll_retired(void)
{
    /* Service released levels as well as late tickets. A mode switch can
       then use the optional slot even if gameplay stops rendering entirely. */
    if(ticket && !expected && me_shadow_poll(ticket)>=0) {
        ticket=0;
        if(!owner || trimming)free_frame();
    }
}
void shadow_frame_tick(void)
{
    /* Normally consumed before the end of the previous frame. Fixtures or
       mode changes may skip that draw, so invalidate it before any new view. */
    if(expected){me_shadow_cancel(ticket);expected=0;}
    poll_retired();
}
ShadowFrameInput *shadow_frame_acquire(LevelShadow *s,const float view[16],const float projection[16],
                                       const float planes[6][4])
{
    poll_retired();
    if(ticket){stats.busy++;return NULL;}
    if(!s->city || !s->player)return NULL;
    if(!me_shadow_available()){stats.unavailable++;return NULL;}
    if(!frame) {
        if(allocation_failed==s){stats.no_memory++;return NULL;}
        frame=shadow_buffer_alloc(sizeof *frame);
        if(!frame){allocation_failed=s;stats.no_memory++;return NULL;}
        /* Flush any dirty allocator lines before the first ME write. */
        sceKernelDcacheWritebackInvalidateRange(frame,sizeof *frame);
    }
    owner=s;
    frame->in.assets=*s;frame->in.actors=0;
    memcpy(frame->in.view,view,sizeof frame->in.view);
    memcpy(frame->in.projection,projection,sizeof frame->in.projection);
    memcpy(frame->in.planes,planes,sizeof frame->in.planes);
    memset(&frame->in.visibility,0,sizeof frame->in.visibility);
    return &frame->in;
}
void shadow_frame_submit(ShadowFrameInput *in)
{
    if(!in->actors && (!in->visibility.sectors || !in->assets.city->placements)){stats.empty++;return;}
    frame->work.phase=0;
    sceKernelDcacheWritebackInvalidateRange(&frame->work,64);
    publish_input(in,offsetof(ShadowFrameInput,actor));
    for(unsigned i=0;i<in->actors;i++) {
        ShadowActorInput *a=&in->actor[i];
        publish_input(a,offsetof(ShadowActorInput,pose)+a->bones*sizeof *a->pose);
        if(a->overlay_bones)publish_input(a->overlay,a->overlay_bones*sizeof *a->overlay);
    }
    ticket=me_shadow_begin_published(shadow_frame_step,(int)(uintptr_t)frame);
    if(ticket){expected=1;stats.submitted++;}
    else stats.busy++;
}
const ShadowFramePackets *shadow_frame_result(void)
{
    if(!expected)return NULL;
    expected=0;
    int result=me_shadow_poll(ticket);
    if(result<0){me_shadow_cancel(ticket);stats.late++;return NULL;}
    ticket=0;
    if(!result){stats.late++;return NULL;}
    ShadowFramePackets *out=&frame->out;
    sceKernelDcacheInvalidateRange(out,offsetof(ShadowFramePackets,range));
    if(out->overflow || out->count>SHADOW_FRAME_PACKETS || out->nv>SHADOW_FRAME_VERTICES ||
       out->ni>SHADOW_FRAME_INDICES || out->city_packets>out->count){stats.overflow++;return NULL;}
    if(out->count) {
        sceKernelDcacheInvalidateRange(out->range,cache_bytes(out->count*sizeof *out->range));
        sceKernelDcacheInvalidateRange(out->vertices,cache_bytes(out->nv*sizeof *out->vertices));
        sceKernelDcacheInvalidateRange(out->indices,cache_bytes(out->ni*sizeof *out->indices));
    }
    stats.ready++;
    return out;
}
void shadow_frame_trim(LevelShadow *s)
{
    if(allocation_failed==s)allocation_failed=NULL;
    if(owner!=s)return;
    expected=0;
    if(ticket) {
        me_shadow_cancel(ticket);
        if(me_shadow_poll(ticket)<0){trimming=1;return;}
        ticket=0;
    }
    free_frame();
}
void shadow_frame_release(LevelShadow *s)
{
    if(allocation_failed==s)allocation_failed=NULL;
    if(owner!=s){level_shadow_free(s);return;}
    expected=0;
    if(ticket) {
        me_shadow_cancel(ticket);
        if(me_shadow_poll(ticket)<0) {
            retired=*s;memset(s,0,sizeof *s);owner=NULL;
            return;
        }
        ticket=0;
    }
    free_frame();
    level_shadow_free(s);
}
void shadow_frame_stats(ShadowFrameStats *out)
{*out=stats;memset(&stats,0,sizeof stats);}
