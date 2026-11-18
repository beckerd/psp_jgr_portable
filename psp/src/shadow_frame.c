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
typedef struct {
    ShadowFrameScene scene;
    float view[16],projection[16];
    unsigned stamp,generation[SHADOW_FRAME_ACTORS+1];
} Capture;
enum { FRONT_NONE, FRONT_WORKER, FRONT_COPY, FRONT_TAIL };
static Capture current,pending,shown;
static ShadowPacketView front;
static unsigned front_location,ticket,discard,trimming,clock_frame,offered,missed;
static unsigned last_submit,scheduled,capacity,failed_capacity;
static unsigned char *storage;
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
        f->out.max_ranges=in->max_ranges;f->out.max_vertices=in->max_vertices;f->out.max_indices=in->max_indices;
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
    w->source_group=SHADOW_CITY_MAX_PLACEMENTS+in->slot[w->actor];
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
    free(storage);storage=NULL;capacity=failed_capacity=0;
    free(frame);frame=NULL;owner=NULL;trimming=scheduled=front_location=0;
    level_shadow_free(&retired);
}
static void cancel_pending(void)
{
    if(ticket && !discard){me_shadow_cancel(ticket);discard=1;stats.cancelled++;}
}
static void forget_view(void)
{
    front_location=FRONT_NONE;scheduled=0;
    cancel_pending();
}
static float distance2(const float a[3],const float b[3])
{
    float x=a[0]-b[0],y=a[1]-b[1],z=a[2]-b[2];return x*x+y*y+z*z;
}
static void camera_eye(const float m[16],float eye[3])
{
    for(unsigned k=0;k<3;k++)eye[k]=-(m[k]*m[3]+m[4+k]*m[7]+m[8+k]*m[11]);
}
static void update_casters(const ShadowFrameScene *scene)
{
    const ShadowFrameScene *old=&current.scene;
    if(old->city.sectors!=scene->city.sectors || old->city.restricted!=scene->city.restricted ||
       (scene->city.restricted && memcmp(old->city.mask,scene->city.mask,sizeof scene->city.mask)))
        current.generation[0]++;
    for(unsigned i=0;i<SHADOW_FRAME_ACTORS;i++) {
        unsigned bit=1u<<i;
        if(((old->actor_mask^scene->actor_mask)&bit) || ((scene->actor_mask&bit) &&
           (old->caster[i].model!=scene->caster[i].model || old->caster[i].event!=scene->caster[i].event ||
            distance2(old->caster[i].position,scene->caster[i].position)>96.f*96.f)))
            current.generation[i+1]++;
    }
}
static int turned(const float a[16],const float b[16],float min_dot)
{
    for(unsigned row=4;row<=8;row+=4)
        if(a[row]*b[row]+a[row+1]*b[row+1]+a[row+2]*b[row+2]<min_dot)return 1;
    return 0;
}
/* Continuous skating can legitimately travel a long distance between poses.
   Check teleports against consecutive views, and large accumulated turns
   against the camera which clipped the geometry. */
static int changed_scene(const ShadowFrameScene *scene,const float view[16],const float projection[16])
{
    if(current.scene.scene!=scene->scene)return 1;
    /* Near/far clipping is baked into each mesh. A change of depth range
       or an abrupt lens, orientation or position change needs new geometry. */
    if(projection[10]!=current.projection[10] || projection[11]!=current.projection[11] ||
       fabsf(projection[0]-current.projection[0])>.25f*fabsf(current.projection[0]) ||
       fabsf(projection[5]-current.projection[5])>.25f*fabsf(current.projection[5]))return 1;
    if(turned(view,current.view,.7071f))return 1;
    float a[3],b[3];camera_eye(current.view,a);camera_eye(view,b);
    return distance2(a,b)>96.f*96.f;
}
static void collect(void)
{
    if(!ticket)return;
    int result=me_shadow_poll(ticket);
    if(result<0)return;
    ticket=0;
    if(discard || !result) {
        discard=0;
        if(!owner || trimming)free_frame();
        return;
    }
    ShadowFramePackets *out=&frame->out;
    sceKernelDcacheInvalidateRange(out,offsetof(ShadowFramePackets,range));
    if(out->overflow || out->count>SHADOW_FRAME_PACKETS || out->nv>SHADOW_FRAME_VERTICES ||
       out->ni>SHADOW_FRAME_INDICES || out->city_packets>out->count){stats.overflow++;return;}
    if(out->count) {
        sceKernelDcacheInvalidateRange(out->range,cache_bytes(out->count*sizeof *out->range));
        sceKernelDcacheInvalidateRange(out->vertices,cache_bytes(out->nv*sizeof *out->vertices));
        sceKernelDcacheInvalidateRange(out->indices,cache_bytes(out->ni*sizeof *out->indices));
    }
    front=shadow_packet_view(out);shown=pending;front_location=FRONT_WORKER;stats.ready++;
    unsigned age=clock_frame-pending.stamp;
    if(age<=SHADOW_REFRESH_FRAMES)stats.ready_by_refresh++;
    if(age>stats.max_ready_age)stats.max_ready_age=age;
}
/* Preserve only used ranges before lending the output back to the ME.
   A finished frame can be drawn directly on all the intervening ticks.
   The GE always uses a separate per-display-list arena copy. */
static int copy_front(void)
{
    if(front_location!=FRONT_WORKER)return 1;
    if(!front.count){front_location=FRONT_COPY;return 1;}
    unsigned ranges=front.count*sizeof *front.range,vertex_at=(ranges+3u)&~3u;
    unsigned vertices=front.nv*sizeof *front.vertices,indices=front.ni*sizeof *front.indices;
    unsigned needed=vertex_at+vertices+indices;
    if(needed>capacity) {
        unsigned want=(needed+4095u)&~4095u;
        if(failed_capacity && want>=failed_capacity)return 0;
        /* The live front is still in the worker slot if growth fails. */
        free(storage);capacity=0;
        storage=shadow_buffer_alloc(want);
        if(!storage){failed_capacity=want;return 0;}
        capacity=want;
    }
    memcpy(storage,front.range,ranges);
    memcpy(storage+vertex_at,front.vertices,vertices);
    memcpy(storage+vertex_at+vertices,front.indices,indices);
    front.range=(const void *)storage;front.vertices=(const void *)(storage+vertex_at);
    front.indices=(const void *)(storage+vertex_at+vertices);front_location=FRONT_COPY;
    return 1;
}
/* Low-memory fallback. Keep the old data at the aligned ends of the three
   shared arrays. The ME is limited to the disjoint prefixes for this job.
   The ranges use whole cache lines and whole elements (six bytes each). */
static void keep_front_in_tail(void)
{
    ShadowFramePackets *out=&frame->out;
    unsigned ranges=((front.count+31u)/32u)*32u;
    unsigned vertices=((front.nv+15u)/16u)*16u;
    unsigned indices=((front.ni+31u)/32u)*32u;
    ShadowFrameRange *r=out->range+SHADOW_FRAME_PACKETS-ranges;
    float (*v)[3]=out->vertices+SHADOW_FRAME_VERTICES-vertices;
    uint16_t *ix=out->indices+SHADOW_FRAME_INDICES-indices;
    memmove(r,front.range,front.count*sizeof *r);memmove(v,front.vertices,front.nv*sizeof *v);
    memmove(ix,front.indices,front.ni*sizeof *ix);
    sceKernelDcacheWritebackInvalidateRange(r,ranges*sizeof *r);
    sceKernelDcacheWritebackInvalidateRange(v,vertices*sizeof *v);
    sceKernelDcacheWritebackInvalidateRange(ix,indices*sizeof *ix);
    front.range=r;front.vertices=v;front.indices=ix;front_location=FRONT_TAIL;
}
void shadow_frame_tick(void)
{
    if(!offered)forget_view();
    offered=0;clock_frame++;
    if(ticket && clock_frame-pending.stamp>SHADOW_JOB_TIMEOUT_FRAMES) {
        cancel_pending();scheduled=0;
    }
    if(front_location && clock_frame-shown.stamp>SHADOW_MAX_AGE){front_location=FRONT_NONE;stats.expired++;}
    if(discard)collect();
}
ShadowFrameInput *shadow_frame_acquire(LevelShadow *s,const float view[16],const float projection[16],
                                       const float planes[6][4],const ShadowFrameScene *scene)
{
    if(owner==s && (front_location || (ticket && !discard) || scheduled)) {
        if(changed_scene(scene,view,projection))forget_view();
        else {
            if(front_location && turned(view,shown.view,.5f)){front_location=FRONT_NONE;scheduled=0;}
            if(ticket && !discard && turned(view,pending.view,.5f)){cancel_pending();scheduled=0;}
        }
    }
    collect();
    if(owner && owner!=s)return NULL;
    offered=1;
    update_casters(scene);current.scene=*scene;current.stamp=clock_frame;
    memcpy(current.view,view,sizeof current.view);memcpy(current.projection,projection,sizeof current.projection);
    if(ticket){stats.busy++;return NULL;}
    if(scheduled && clock_frame-last_submit<SHADOW_REFRESH_FRAMES)return NULL;
    if(!s->city || !s->player)return NULL;
    if(!me_shadow_available()){stats.unavailable++;return NULL;}
    if(!frame) {
        if(allocation_failed==s){stats.no_memory++;return NULL;}
        frame=shadow_buffer_alloc(sizeof *frame);
        if(!frame){allocation_failed=s;stats.no_memory++;return NULL;}
        sceKernelDcacheWritebackInvalidateRange(frame,sizeof *frame);
    }
    owner=s;
    frame->in.assets=*s;frame->in.actors=0;frame->in.visibility=scene->city;
    memcpy(frame->in.view,view,sizeof frame->in.view);
    memcpy(frame->in.projection,projection,sizeof frame->in.projection);
    memcpy(frame->in.planes,planes,sizeof frame->in.planes);
    return &frame->in;
}
void shadow_frame_submit(ShadowFrameInput *in)
{
    if(!in->actors && (!in->visibility.sectors || !in->assets.city->placements)) {
        stats.empty++;front_location=FRONT_NONE;scheduled=1;last_submit=clock_frame;return;
    }
    if(!copy_front()){stats.storage_limited++;keep_front_in_tail();}
    in->max_ranges=SHADOW_FRAME_PACKETS;in->max_vertices=SHADOW_FRAME_VERTICES;in->max_indices=SHADOW_FRAME_INDICES;
    if(front_location==FRONT_TAIL) {
        in->max_ranges=(unsigned)(front.range-frame->out.range);
        in->max_vertices=(unsigned)(front.vertices-frame->out.vertices);
        in->max_indices=(unsigned)(front.indices-frame->out.indices);
    }
    frame->work.phase=0;
    sceKernelDcacheWritebackInvalidateRange(&frame->work,64);
    publish_input(in,offsetof(ShadowFrameInput,actor));
    for(unsigned i=0;i<in->actors;i++) {
        ShadowActorInput *a=&in->actor[i];
        publish_input(a,offsetof(ShadowActorInput,pose)+a->bones*sizeof *a->pose);
        if(a->overlay_bones)publish_input(a->overlay,a->overlay_bones*sizeof *a->overlay);
    }
    ticket=me_shadow_begin_published(shadow_frame_step,(int)(uintptr_t)frame);
    if(ticket){pending=current;last_submit=clock_frame;scheduled=1;discard=missed=0;stats.submitted++;}
    else stats.busy++;
}
int shadow_frame_result(ShadowFrameDisplay *display)
{
    if(!offered){forget_view();return 0;}
    collect();
    if(ticket && !discard && !missed){stats.late++;missed=1;}
    if(!front_location){stats.blank++;return 0;}
    if(!front.count)return 0;
    unsigned age=clock_frame-shown.stamp;
    display->caster_mask=0;
    for(unsigned i=0;i<=SHADOW_FRAME_ACTORS;i++)
        if(shown.generation[i]==current.generation[i])display->caster_mask|=1u<<i;
    if(!((front.city_packets && (display->caster_mask&1u)) ||
         (front.count>front.city_packets && ((display->caster_mask>>1)&shown.scene.actor_mask)))) {
        stats.blank++;return 0;
    }
    display->packets=front;display->source_view=age ? shown.view:NULL;
    if(age) {
        stats.held++;
        if(age>stats.max_age)stats.max_age=age;
        for(unsigned i=0;i<SHADOW_FRAME_ACTORS;i++)for(unsigned k=0;k<3;k++)
            display->actor_delta[i][k]=current.scene.caster[i].position[k]-shown.scene.caster[i].position[k];
    }
    return 1;
}
void shadow_frame_trim(LevelShadow *s)
{
    if(allocation_failed==s)allocation_failed=NULL;
    if(owner!=s)return;
    forget_view();offered=0;
    if(ticket){trimming=1;collect();}
    else free_frame();
}
void shadow_frame_release(LevelShadow *s)
{
    if(allocation_failed==s)allocation_failed=NULL;
    if(owner==s) {
        shadow_frame_trim(s);
        if(ticket) {
            retired=*s;memset(s,0,sizeof *s);owner=NULL;
            return;
        }
    }
    level_shadow_free(s);
}
void shadow_frame_stats(ShadowFrameStats *out)
{*out=stats;memset(&stats,0,sizeof stats);}
