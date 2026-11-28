#include "shadow_frame.h"
#include "shadow_city_job.h"
#include "me_queue.h"
#include "shadow_buffer.h"
#include "gfx.h"
#if JGR_VIEW_DIAGNOSTIC
#include "view_probe.h"
#endif
#include <pspkernel.h>
#include <stddef.h>
#include <stdlib.h>

typedef struct {
    unsigned phase,actor,city_done,actor_done,source_group,continuation,shared_range,windings_started;
    ShadowCityJob city;
    union {
        ShadowActorJob actor_job;
        ShadowWindingJob windings;
        ShadowCityRotations rotations;
        struct {unsigned vertex,range,first,end,outer;unsigned char code[SHADOW_FRAME_VERTICES];} screen;
    };
    ShadowPacketBuilder packet;
} ShadowFrameWork;
typedef struct {
    ShadowFrameInput in;
    ShadowFrameWork work __attribute__((aligned(64)));
    ShadowFramePackets out __attribute__((aligned(64)));
} ShadowFrame;
/* Side planes in shadow_clip_setup use a guard of six NDC units. */
#define CITY_SIDE_GUARD 2.f
static ShadowFrame *frame;
static LevelShadow *owner,*allocation_failed,*cpu_owner;
static LevelShadow retired;
typedef struct {
    ShadowFrameScene scene;
    float view[16],projection[16];
    unsigned stamp,generation[SHADOW_FRAME_ACTORS+1];
} Capture;
enum { FRONT_NONE, FRONT_WORKER, FRONT_COPY, FRONT_TAIL };
typedef struct {
    Capture shown;
    ShadowPacketView packets;
    unsigned location,last_submit,scheduled,capacity,failed_capacity,visible_actors;
    unsigned published;
    unsigned char *storage;
} Held;
static Capture current,pending;
static Held city_front,actor_front;
static ShadowStationaryWindings held_city_windings;
static float city_planes[6][4];
static unsigned ticket,discard,trimming,clock_frame,offered,missed,city_expected;
static unsigned timely_city_jobs,timely_actor_jobs;
static ShadowFrameStats stats;
static int ge_pinned;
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
    if(w->phase==1 && !w->continuation) {
        const LevelShadow *s=&f->in.assets;
        unsigned model=s->placements[w->source_group].model;
        unsigned rotation=s->city_prepared ? s->city_prepared[w->source_group].rotation_slot:0;
        const ShadowCityMesh *verified=rotation ? s->city_mesh[rotation-1]:NULL;
        w->packet.closed_city=verified && verified->closed;
        w->packet.dense_city_indices=w->city.mesh ? w->city.mesh->ni :
            (s->dense_city_models[model/32]&(1u<<(model%32))) ?
            s->models[model].ni:0;
    }
    shadow_packet_source(&w->packet,&f->out,w->phase==2,w->source_group,w->continuation,v,nv,ix,ni);
}
/* Partition already clipped city triangles by a single common screen plane.
   Depth-fail stencil uses one operation across every triangle of a face
   pass, so order within a range commutes even at saturation. Keep every
   index in the result for cameras beyond the certified motion envelope. */
static int partition_city_step(ShadowFrame *f)
{
    ShadowFrameWork *w=&f->work;ShadowFramePackets *out=&f->out;
    if(w->screen.vertex<out->nv) {
        unsigned end=w->screen.vertex+128;
        if(end>out->nv)end=out->nv;
        for(;w->screen.vertex<end;w->screen.vertex++)
            w->screen.code[w->screen.vertex]=(unsigned char)shadow_screen_tiers(out->vertices[w->screen.vertex],out->screen_lens);
        return 0;
    }
    unsigned budget=96;
    while(w->screen.range<out->count && budget) {
        ShadowFrameRange *r=out->range+w->screen.range;
        if(!w->screen.end){w->screen.first=r->first;w->screen.outer=w->screen.end=r->first+r->count;}
        /* The two sector owners share the existing winding partition. */
        if(!r->shared_city) {
            while(w->screen.first<w->screen.end && budget) {
                uint16_t *tri=out->indices+w->screen.first;
                /* [unclassified | short-motion exterior | wide-motion exterior] */
                unsigned outside=w->screen.code[tri[0]] & w->screen.code[tri[1]] & w->screen.code[tri[2]];
                if(outside) {
                    w->screen.end-=3;
                    uint16_t *last=out->indices+w->screen.end;
                    for(unsigned k=0;k<3;k++){uint16_t swap=last[k];last[k]=tri[k];tri[k]=swap;}
                    if(outside&0xf0u) {
                        w->screen.outer-=3;
                        uint16_t *tail=out->indices+w->screen.outer;
                        for(unsigned k=0;k<3;k++){uint16_t swap=tail[k];tail[k]=last[k];last[k]=swap;}
                    }
                } else w->screen.first+=3;
                budget--;
            }
            if(w->screen.first<w->screen.end)return 0;
            unsigned unit=shadow_tail_unit(r);
            r->outside[0]=(r->first+r->count-w->screen.outer)/unit;
            r->outside[1]=(r->first+r->count-w->screen.end)/unit;
        }
        w->screen.range++;w->screen.end=0;
    }
    return w->screen.range==out->count;
}
/* Each skater packet keeps all of its indices. Reuse the worker's winding
   scratch after the last bone is consumed. Leaving the ordinary per-slice
   yields in place lets the mixer preempt this optional work. */
static int partition_skater_step(ShadowFrame *f)
{
    ShadowFrameWork *w=&f->work;ShadowFramePackets *out=&f->out;
    if(w->shared_range>=out->count)return 1;
    ShadowFrameRange *r=out->range+w->shared_range;
    uint16_t *indices=out->indices+out->city_indices+r->first;
    ShadowWindingJob *job=&w->windings;
    if(!w->windings_started && r->count<=255u*3u) {
        w->windings_started=shadow_winding_begin(job,indices,r->count,out->windings.projection,NULL);
        if(w->windings_started)job->held_lens=out->windings.projection;
    }
    if(w->windings_started) {
        if(!shadow_winding_step(job,out->vertices+out->city_vertices,indices))return 0;
        if(job->classes[0]+job->classes[1]+job->classes[2]) {
            ShadowCityWindings cuts;
            shadow_winding_pack(job,indices,w->packet.indices,&cuts);
            memcpy(indices,w->packet.indices,r->count*sizeof *indices);
            r->actor.cw_only=job->classes[1]/3;r->actor.ccw_only=job->classes[2]/3;
            r->outside[1]=r->outside[0]=job->classes[0]/3;
        }
    }
    w->windings_started=0;
    return ++w->shared_range==out->count;
}
static int prepare_chunk(ShadowFrame *f)
{
    ShadowFrameInput *in=&f->in;
    ShadowFrameWork *w=&f->work;
    if(!w->phase) {
        shadow_packet_begin(&w->packet,&f->out,in->projection);
        /* A held city volume can turn its distant side vertices past
           the GE's XY limit. Clip these captures at +/-2 NDC, leaving half
           a viewport on each side for camera movement between updates. */
        if(in->update_city && w->packet.clip.perspective) {
            for(unsigned i=0;i<4;i++)w->packet.clip.p[i][i/2]*=6.f/CITY_SIDE_GUARD;
        }
        f->out.max_ranges=in->max_ranges;f->out.max_vertices=in->max_vertices;f->out.max_indices=in->max_indices;
        w->city.placement=w->city.index=w->actor=w->actor_done=w->city_done=w->windings_started=0;
        w->city_done=!in->update_city;
        w->city.rotations=&w->rotations;w->rotations.valid=0;
        w->city.far_depth=-w->packet.clip.far_center[2];
        w->packet.separate_pieces=in->assets.city->placements!=0;
        w->phase=1;
    }
    if(f->out.overflow)return 1;
    if(w->phase==4)return partition_skater_step(f);
    if(w->phase==5)return partition_city_step(f);
    if(w->packet.count) {
        shadow_packet_step(&w->packet,&f->out);
        if(w->phase==1 && in->assets.shared_city_second && w->source_group==in->assets.shared_city_first &&
           w->shared_range<f->out.count)f->out.range[w->shared_range].shared_city=1;
        return f->out.overflow!=0;
    }
    if(w->phase==1) {
        if(!w->city_done) {
            w->source_group=w->city.placement;
            w->continuation=w->city.index!=0;
            if(w->city.placement<in->assets.city->placements)
                w->packet.sector=in->assets.placements[w->city.placement].sector;
            const LevelShadow *s=&in->assets;
            if(s->shared_city_second && w->city.placement==s->shared_city_first) {
                unsigned other=s->placements[s->shared_city_second].sector;
                unsigned sector=w->packet.sector;
                if(!w->city.index)w->shared_range=f->out.count;
                /* Prepare either owner's mesh when its sibling is admitted.
                   Replay filters the two source-order ranges independently. */
                ShadowCityVisibility either=in->visibility;
                if(either.mask[other/32]&(1u<<(other%32)))either.mask[sector/32]|=1u<<(sector%32);
                w->city_done=shadow_city_job_step(&w->city,s,&either,in->view,in->planes,capture,f);
                return 0;
            }
            if(s->shared_city_second && w->city.placement==s->shared_city_second) {
                ShadowFrameRange *first=f->out.range+w->shared_range;
                if(w->shared_range<f->out.count && first->sector==s->placements[s->shared_city_first].sector &&
                   first->shared_city) {
                    if(f->out.count==f->out.max_ranges){f->out.overflow=1;return 1;}
                    uint16_t *ix=f->out.indices+first->first;
                    ShadowCityWindings *cuts=&f->out.windings;
                    if(!w->windings_started && shadow_winding_projection(cuts->projection,in->projection))
                        w->windings_started=shadow_winding_begin(&w->windings,ix,first->count,cuts->projection,NULL);
                    if(w->windings_started) {
                        if(!shadow_winding_step(&w->windings,f->out.vertices,ix))return 0;
                        /* No active city source remains in the packet builder.
                           Its index scratch is free until the next placement. */
                        shadow_winding_pack(&w->windings,ix,w->packet.indices,cuts);
                        memcpy(ix,w->packet.indices,first->count*sizeof *ix);
                        /* The shared-caster winding job borrowed the same scratch. */
                        w->rotations.valid=0;
                    }
                    ShadowFrameRange *second=&f->out.range[f->out.count++];*second=*first;
                    second->sector=(unsigned char)w->packet.sector;
                    second->placement=(uint16_t)s->shared_city_second;
                    f->out.city_packets++;f->out.city_meshes++;
                }
                w->city_done=++w->city.placement==s->city->placements;
                return 0;
            }
            w->city_done=shadow_city_job_step(&w->city,&in->assets,&in->visibility,in->view,in->planes,capture,f);
            return 0;
        }
        /* Each layer has local indices, so it can be kept while the other
           is refreshed with a different camera or vertex count. */
        f->out.city_vertices=f->out.nv;f->out.city_indices=f->out.ni;
        f->out.city_clipped=f->out.clipped;
        if(in->actors && in->update_city)
            shadow_clip_frame_setup(&w->packet.clip,in->projection);
        float lens[4];
        if(in->partition_city && in->update_city && f->out.count && shadow_winding_projection(lens,in->projection)) {
            memcpy(f->out.screen_lens,lens,sizeof f->out.screen_lens);
            w->screen.vertex=w->screen.range=w->screen.first=w->screen.end=0;
            w->phase=3;
        } else {w->phase=2;w->actor_job.phase=0;}
    }
    if(w->phase==3) {
        if(!partition_city_step(f))return 0;
        w->phase=2;w->actor_job.phase=0;
    }
    if(w->actor_done) {
        w->actor++;
        w->actor_job.phase=w->actor_done=0;
    }
    if(w->actor>=in->actors) {
        if(!in->partition_actor || f->out.city_packets || !f->out.count ||
           !shadow_winding_projection(f->out.windings.projection,in->projection))return 1;
        if(in->partition_actor==1) {
            memcpy(f->out.screen_lens,f->out.windings.projection,sizeof f->out.screen_lens);
            w->screen.vertex=w->screen.range=w->screen.first=w->screen.end=0;
            w->phase=5;return partition_city_step(f);
        }
        w->phase=4;w->shared_range=0;w->windings_started=0;
        return partition_skater_step(f);
    }
    w->source_group=SHADOW_CITY_MAX_PLACEMENTS+in->slot[w->actor];
    w->continuation=0;
    int result=shadow_actor_job_step(&w->actor_job,&in->assets,&in->actor[w->actor],in->view,in->projection,0,capture,f);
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
    if(s->city_prepared)sceKernelDcacheWritebackRange(s->city_prepared,s->city->placements*sizeof *s->city_prepared);
    for(unsigned i=0;i<SHADOW_CITY_ROTATIONS;i++)if(s->city_mesh[i]) {
        const ShadowCityMesh *m=s->city_mesh[i];
        sceKernelDcacheWritebackRange((void *)m,sizeof *m+m->ni*sizeof *m->indices+m->nv);
    }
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
static void fence_ge(void)
{
    if(!ge_pinned)return;
    /* In ordinary city gameplay gfx_begin already fenced the previous
       list. A handoff or an early actor job can arrive before that fence. */
    gfx_wait_idle();
    ge_pinned=0;
}
static void free_frame(void)
{
    fence_ge();
    free(city_front.storage);free(actor_front.storage);
    city_front=(Held){0};actor_front=(Held){0};
    free(frame);frame=NULL;owner=NULL;trimming=0;
    level_shadow_free(&retired);
}
static void cancel_pending(void)
{
    if(ticket && !discard){me_shadow_cancel(ticket);discard=1;stats.cancelled++;}
}
static void forget_view(void)
{
    timely_city_jobs=timely_actor_jobs=0;
    city_front.location=actor_front.location=FRONT_NONE;
    city_front.scheduled=actor_front.scheduled=0;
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
        timely_city_jobs=timely_actor_jobs=0;
        discard=0;
        if(!owner || trimming)free_frame();
        return;
    }
    ShadowFramePackets *out=&frame->out;
    sceKernelDcacheInvalidateRange(out,offsetof(ShadowFramePackets,range));
    if(out->overflow || out->count>SHADOW_FRAME_PACKETS || out->nv>SHADOW_FRAME_VERTICES ||
       out->ni>SHADOW_FRAME_INDICES || out->city_packets>out->count ||
       out->city_vertices>out->nv || out->city_indices>out->ni || out->city_clipped>out->clipped) {
        timely_city_jobs=timely_actor_jobs=0;stats.overflow++;return;
    }
    if(out->count) {
        sceKernelDcacheInvalidateRange(out->range,cache_bytes(out->count*sizeof *out->range));
        sceKernelDcacheInvalidateRange(out->vertices,cache_bytes(out->nv*sizeof *out->vertices));
        sceKernelDcacheInvalidateRange(out->indices,cache_bytes(out->ni*sizeof *out->indices));
    }
    unsigned age=clock_frame-pending.stamp;
    if(frame->in.update_city) {
        stats.partition_ready+=frame->in.partition_city!=0;
        if(age>1)timely_city_jobs=0;
        else if(timely_city_jobs<2)timely_city_jobs++;
        held_city_windings.count=0;
        city_front.packets=shadow_city_packet_view(out);
        memcpy(city_planes,frame->in.planes,sizeof city_planes);
        city_front.shown=pending;city_front.location=FRONT_WORKER;stats.city_ready++;
#if JGR_VIEW_DIAGNOSTIC
        view_probe_city_ready();
#endif
        if(age<=SHADOW_CITY_REFRESH_FRAMES)stats.city_ready_by_refresh++;
    }
    if(frame->in.update_actors) {
        if(age>1)timely_actor_jobs=0;else if(timely_actor_jobs<2)timely_actor_jobs++;
        actor_front.packets=shadow_actor_packet_view(out);
        actor_front.visible_actors=out->actor_mask;
        actor_front.shown=pending;actor_front.location=FRONT_WORKER;stats.actor_ready++;
        if(age<=SHADOW_ACTOR_REFRESH_FRAMES)stats.actor_ready_by_refresh++;
    }
    stats.ready++;
    if(age<=(frame->in.update_actors?SHADOW_ACTOR_REFRESH_FRAMES:SHADOW_CITY_REFRESH_FRAMES))stats.ready_by_refresh++;
    if(age>stats.max_ready_age)stats.max_ready_age=age;
}
/* Preserve the live part of each layer before loaning the work buffer to
   another job. reserve_output fences direct GE reads before moving it. */
static void copy_front(Held *held)
{
    if(held->location!=FRONT_WORKER)return;
    ShadowPacketView *v=&held->packets;
    if(!v->count){held->location=FRONT_COPY;return;}
    unsigned ranges=v->count*sizeof *v->range,vertex_at=(ranges+3u)&~3u;
    unsigned vertices=v->nv*sizeof *v->vertices,indices=v->ni*sizeof *v->indices;
    unsigned needed=vertex_at+vertices+indices;
    if(needed>held->capacity) {
        unsigned want=(needed+4095u)&~4095u;
        if(held->failed_capacity && want>=held->failed_capacity)return;
        free(held->storage);held->capacity=0;
        held->storage=shadow_buffer_alloc(want);
        if(!held->storage){held->failed_capacity=want;return;}
        held->capacity=want;
    }
    unsigned char *storage=held->storage;
    memcpy(storage,v->range,ranges);
    memcpy(storage+vertex_at,v->vertices,vertices);
    memcpy(storage+vertex_at+vertices,v->indices,indices);
    held->published=0;
    v->range=(const void *)storage;v->vertices=(const void *)(storage+vertex_at);
    v->indices=(const void *)(storage+vertex_at+vertices);held->location=FRONT_COPY;
}
/* Under heap pressure keep active slices at the back of the worker arrays.
   Their order in all three arrays matches. Move the rightmost slice first,
   always towards higher addresses, so no live source can be overwritten. */
static void reserve_output(ShadowFrameInput *in)
{
    fence_ge();
    Held *held[2];unsigned n=0;
    Held *layers[2]={&city_front,&actor_front};
    for(unsigned i=0;i<2;i++) {
        copy_front(layers[i]);
        if(layers[i]->location==FRONT_WORKER || layers[i]->location==FRONT_TAIL)held[n++]=layers[i];
    }
    unsigned ranges=SHADOW_FRAME_PACKETS,vertices=SHADOW_FRAME_VERTICES,indices=SHADOW_FRAME_INDICES;
    if(n) {
        stats.storage_limited++;
        if(n==2 && held[0]->packets.range<held[1]->packets.range) {
            Held *swap=held[0];held[0]=held[1];held[1]=swap;
        }
        ShadowFramePackets *out=&frame->out;
        for(unsigned i=0;i<n;i++) {
            ShadowPacketView *v=&held[i]->packets;
            ranges-=v->count;vertices-=v->nv;indices-=v->ni;
            memmove(out->range+ranges,v->range,v->count*sizeof *out->range);
            memmove(out->vertices+vertices,v->vertices,v->nv*sizeof *out->vertices);
            memmove(out->indices+indices,v->indices,v->ni*sizeof *out->indices);
            v->range=out->range+ranges;v->vertices=out->vertices+vertices;v->indices=out->indices+indices;
            held[i]->location=FRONT_TAIL;
        }
        /* Ranges, 12-byte vertices, and two-byte indices
           must end the ME prefix on whole 64-byte cache lines. */
        ranges&=~31u;vertices&=~15u;indices&=~31u;
        sceKernelDcacheWritebackInvalidateRange(out->range+ranges,(SHADOW_FRAME_PACKETS-ranges)*sizeof *out->range);
        sceKernelDcacheWritebackInvalidateRange(out->vertices+vertices,(SHADOW_FRAME_VERTICES-vertices)*sizeof *out->vertices);
        sceKernelDcacheWritebackInvalidateRange(out->indices+indices,(SHADOW_FRAME_INDICES-indices)*sizeof *out->indices);
    }
    in->max_ranges=ranges;in->max_vertices=vertices;in->max_indices=indices;
}
static void expire_front(Held *held)
{
    if(held->location && clock_frame-held->shown.stamp>SHADOW_MAX_AGE) {
        held->location=FRONT_NONE;stats.expired++;
    }
}
void shadow_frame_tick(void)
{
    if(!offered)forget_view();
    offered=0;cpu_owner=NULL;clock_frame++;
    if(ticket && clock_frame-pending.stamp>SHADOW_JOB_TIMEOUT_FRAMES) {
        /* The worker may have published its result since the last draw. */
        collect();
        if(ticket) {
            cancel_pending();
            if(frame->in.update_city)city_front.scheduled=0;
            if(frame->in.update_actors)actor_front.scheduled=0;
        }
    }
    expire_front(&actor_front);
    if(discard)collect();
}
static void check_front_camera(Held *held,const float view[16])
{
    if(held->location && turned(view,held->shown.view,.5f)) {
        held->location=FRONT_NONE;held->scheduled=0;
    }
}
static int refresh_due(Held *held,int wanted,unsigned period)
{
    if(!wanted){held->location=FRONT_NONE;held->scheduled=0;return 0;}
    return !held->scheduled || clock_frame-held->last_submit>=period;
}
static int city_wanted(const ShadowFrameScene *scene)
{
    const ShadowCityVisibility *c=&scene->city;
    return c->sectors && (!c->restricted || c->mask[0] || c->mask[1] || c->mask[2] || c->mask[3]);
}
static int allocate_frame(LevelShadow *s)
{
    frame=shadow_buffer_alloc(sizeof *frame);
    if(!frame)return 0;
    sceKernelDcacheWritebackInvalidateRange(frame,sizeof *frame);
    owner=s;allocation_failed=NULL;
    return 1;
}
void shadow_frame_reserve(LevelShadow *s)
{
    /* Required assets are resident. Claim a contiguous block before the
       optional character pipeline subdivides it. Acquire can retry later. */
    if(!frame && !ticket && s->city && s->player && me_shadow_available())allocate_frame(s);
}
const ShadowFrameScene *shadow_frame_cpu_required(void)
{return offered && cpu_owner ? &current.scene:NULL;}
ShadowFrameInput *shadow_frame_acquire(LevelShadow *s,const float view[16],const float projection[16],
                                       const float planes[6][4],const ShadowFrameScene *scene)
{
    cpu_owner=NULL;
    if(owner==s && (city_front.scheduled || actor_front.scheduled || ticket)) {
        if(changed_scene(scene,view,projection))forget_view();
        else {
            check_front_camera(&city_front,view);check_front_camera(&actor_front,view);
            if(ticket && !discard && turned(view,pending.view,.5f)) {
                cancel_pending();city_front.scheduled=actor_front.scheduled=0;
            }
        }
    }
    collect();
    if(owner && owner!=s)return NULL;
    offered=1;
    update_casters(scene);current.scene=*scene;current.stamp=clock_frame;
    memcpy(current.view,view,sizeof current.view);memcpy(current.projection,projection,sizeof current.projection);
    city_expected=s->city && s->city->placements && city_wanted(scene);
    int city=refresh_due(&city_front,city_expected,SHADOW_CITY_REFRESH_FRAMES);
    /* City placements are immutable for this owner. Reuse even an empty
       result while every clipping and visibility input still matches. Age
       a moving camera's packet from the last matching frame. */
    const Capture *shown=&city_front.shown;
    if(city_front.location && shown->scene.scene==scene->scene &&
       !memcmp(shown->view,view,sizeof shown->view) &&
       !memcmp(shown->projection,projection,sizeof shown->projection) &&
       !memcmp(&shown->scene.city,&scene->city,sizeof scene->city) &&
       !memcmp(city_planes,planes,sizeof city_planes)) {
        city_front.shown.stamp=clock_frame;
        city=0;
    } else expire_front(&city_front);
    int actors=refresh_due(&actor_front,scene->actor_mask!=0,SHADOW_ACTOR_REFRESH_FRAMES);
    if(ticket){stats.busy++;return NULL;}
    if(!city && !actors)return NULL;
    if(!s->city || !s->player)return NULL;
    if(!me_shadow_available()){cpu_owner=s;stats.unavailable++;return NULL;}
    if(!frame && (allocation_failed==s || !allocate_frame(s))) {
        allocation_failed=cpu_owner=s;stats.no_memory++;return NULL;
    }
    frame->in.assets=*s;frame->in.actors=0;frame->in.visibility=scene->city;
    frame->in.update_city=city;frame->in.update_actors=actors;
    frame->in.partition_city=frame->in.partition_actor=0;
    /* Spend spare worker time only after two prompt captures. During camera
       or caster motion, prepare just the reusable offscreen tails. */
    if(actors && timely_actor_jobs>=2 && s->city->stage==6 && !s->city->placements) {
        const Capture *old=&actor_front.shown;
        frame->in.partition_actor=1+(actor_front.location &&
            !memcmp(view,old->view,sizeof old->view) &&
            !memcmp(scene->caster,old->scene.caster,sizeof scene->caster));
    }
    memcpy(frame->in.view,view,sizeof frame->in.view);
    memcpy(frame->in.projection,projection,sizeof frame->in.projection);
    memcpy(frame->in.planes,planes,sizeof frame->in.planes);
    return &frame->in;
}
void shadow_frame_submit(ShadowFrameInput *in)
{
    if(in->update_actors && !in->actors) {
        actor_front.location=FRONT_NONE;actor_front.scheduled=1;actor_front.last_submit=clock_frame;
        in->update_actors=0;stats.empty++;
    }
    if(!in->update_city && !in->update_actors)return;
    /* Preparing invisible triangle runs is optional. First deliver full
       geometry, then spend worker time on them only after two city captures
       finished by the following display frame. A busy worker supplies plain
       geometry with the same actor and audio scheduling budget as before. */
    int partition_requested=in->partition_city!=0;
    if(timely_city_jobs<2)in->partition_city=0;
    reserve_output(in);
    frame->work.phase=0;
    sceKernelDcacheWritebackInvalidateRange(&frame->work,64);
    publish_input(in,offsetof(ShadowFrameInput,actor));
    for(unsigned i=0;i<in->actors;i++) {
        ShadowActorInput *a=&in->actor[i];
        publish_input(a,offsetof(ShadowActorInput,pose)+a->bones*sizeof *a->pose);
        if(a->overlay_bones)publish_input(a->overlay,a->overlay_bones*sizeof *a->overlay);
    }
    ticket=me_shadow_begin_published(shadow_frame_step,(int)(uintptr_t)frame);
    if(ticket) {
        stats.partition_requested+=partition_requested;
        stats.partition_admitted+=in->partition_city!=0;
        pending=current;discard=missed=0;stats.submitted++;
        if(in->update_city){
            city_front.last_submit=clock_frame;city_front.scheduled=1;stats.city_submitted++;
#if JGR_VIEW_DIAGNOSTIC
            view_probe_city_submit();
#endif
        }
        if(in->update_actors){actor_front.last_submit=clock_frame;actor_front.scheduled=1;stats.actor_submitted++;}
    }else stats.busy++;
}
static int visible_city(ShadowFrameDisplay *display)
{
    const ShadowCityVisibility *vis=&current.scene.city;
    for(unsigned i=0;i<4;i++) {
        unsigned first=i*32,n=vis->sectors>first?vis->sectors-first:0;
        unsigned mask=n>=32 ? ~0u:(1u<<n)-1u;
        display->city_sector_mask[i]=vis->restricted ? mask&vis->mask[i]:mask;
    }
    if(!city_expected)return 0;
    if(!city_front.location){stats.city_blank++;return 0;}
    const ShadowPacketView *v=&city_front.packets;
    if(!v->count)return 0;
    const ShadowCityVisibility *old=&city_front.shown.scene.city;
    if(vis->sectors!=old->sectors || (vis->restricted &&
       (!old->restricted || memcmp(vis->mask,old->mask,sizeof vis->mask)))) {
        unsigned filtered=0;
        for(unsigned i=0;i<v->count;i++) {
            unsigned sector=v->range[i].sector;
            if(!(display->city_sector_mask[sector/32]&(1u<<(sector%32))))filtered++;
        }
        stats.city_filtered+=filtered;
        if(filtered==v->count){stats.city_all_filtered++;return 0;}
    }
    if(clock_frame!=city_front.shown.stamp)stats.city_held++;
    display->city=*v;display->city_view=city_front.shown.view;
    if(city_front.location==FRONT_COPY) {
        display->city_windings=&held_city_windings;
        display->city_order=(uint16_t *)v->indices;
    }
    return 1;
}
static void publish_held(Held *held)
{
    if(held->location!=FRONT_COPY || held->published)return;
    const ShadowPacketView *p=&held->packets;
    /* Vertices and indices share one aligned allocation. ME results are
       already in main memory and compacted tails are published on move. */
    publish_input((void *)p->vertices,p->nv*sizeof *p->vertices+p->ni*sizeof *p->indices);
    held->published=1;
}
void shadow_frame_pin_display(ShadowFrameDisplay *display)
{
    if(!display->city.count && !display->actors.count)return;
    if(display->city.count)publish_held(&city_front);
    if(display->actors.count)publish_held(&actor_front);
    display->ge_pinned=ge_pinned=1;
}
int shadow_frame_result(ShadowFrameDisplay *display)
{
    *display=(ShadowFrameDisplay){0};
    if(!offered){forget_view();return 0;}
    collect();
    if(ticket && !discard && !missed){stats.late++;missed=1;}
    unsigned age=0,city_blanks=stats.city_blank,actor_blanks=stats.actor_blank;
    if(visible_city(display)) {
        display->caster_mask=1u;age=clock_frame-city_front.shown.stamp;
    }
    if(current.scene.actor_mask) {
        if(!actor_front.location)stats.actor_blank++;
        else if(actor_front.packets.count) {
            unsigned actors=current.scene.actor_mask&actor_front.visible_actors;
            for(unsigned i=0;i<SHADOW_FRAME_ACTORS;i++)if(actors&(1u<<i)) {
                if(actor_front.shown.generation[i+1]!=current.generation[i+1])continue;
                display->caster_mask|=2u<<i;
                for(unsigned k=0;k<3;k++)
                    display->actor_delta[i][k]=current.scene.caster[i].position[k]-actor_front.shown.scene.caster[i].position[k];
            }
            if(display->caster_mask>>1) {
                display->actors=actor_front.packets;display->actor_view=actor_front.shown.view;
                unsigned actor_age=clock_frame-actor_front.shown.stamp;
                if(!actor_age)stats.actor_draw_age0++;
                else if(actor_age==1)stats.actor_draw_age1++;
                else stats.actor_draw_age2plus++;
                if(actor_age>stats.actor_draw_max_age)stats.actor_draw_max_age=actor_age;
                if(actor_age>age)age=actor_age;
            }else stats.actor_blank++;
        }
    }
    if(!display->caster_mask) {
        if(city_blanks!=stats.city_blank || actor_blanks!=stats.actor_blank)stats.blank++;
        return 0;
    }
    if(age){stats.held++;if(age>stats.max_age)stats.max_age=age;}
    return 1;
}
static int inside_sides(float x,float y,float depth,float half_x,float half_y)
{
    return fabsf(x)<depth*half_x && fabsf(y)<depth*half_y;
}
/* A perspective frustum is the cone spanned by its four corner rays.
   At fixed display depth both side tests are linear. Along each ray their
   extrema after division by depth are at the near plane or at infinity. */
static int city_replay_covered(const Capture *saved,const Capture *now)
{
    if(!memcmp(saved->view,now->view,sizeof now->view) &&
       !memcmp(saved->projection,now->projection,sizeof now->projection))return 1;
    float old_lens[4],lens[4],m[16];
    if(!shadow_winding_projection(old_lens,saved->projection) ||
       !shadow_winding_projection(lens,now->projection) ||
       !(lens[3]<0.f && lens[2]<0.f))return 0;
    shadow_replay_matrix(m,now->view,saved->view);
    float inv_near=(lens[2]-1.f)/lens[3]*1.002f;
    float display_x=1.f/lens[0],display_y=1.f/lens[1];
    float saved_x=1.f/old_lens[0],saved_y=1.f/old_lens[1];
    const float inner=CITY_SIDE_GUARD-.005f,outer=CITY_SIDE_GUARD+.005f;
    float tx=m[3]*inv_near,ty=m[7]*inv_near,tz=m[11]*inv_near;
    float ox=-(m[0]*tx+m[4]*ty+m[8]*tz);
    float oy=-(m[1]*tx+m[5]*ty+m[9]*tz);
    float oz=-(m[2]*tx+m[6]*ty+m[10]*tz);
    for(unsigned i=0;i<4;i++) {
        float x=(i&1)?display_x:-display_x,y=(i&2)?display_y:-display_y;
        /* The visible display cone must stay inside the saved +/-2 cut.
           Shrink the tested guard slightly to allow for GE float24. */
        float a=m[0]*x+m[4]*y-m[8],b=m[1]*x+m[5]*y-m[9];
        float z=m[10]-m[2]*x-m[6]*y;
        if(!inside_sides(a,b,z,inner*saved_x,inner*saved_y) ||
           !inside_sides(a+ox,b+oy,z-oz,inner*saved_x,inner*saved_y))return 0;
        /* Conversely, a saved corner ray must project inside the GE XY
           register range (0..4095 around center 2048) after near clipping.
           If its new depth slope z is positive, x at display depth d is
           (a/z)*(d + translation.z) + translation.x. */
        x=(i&1)?outer*saved_x:-outer*saved_x;y=(i&2)?outer*saved_y:-outer*saved_y;
        a=m[0]*x+m[1]*y-m[2];b=m[4]*x+m[5]*y-m[6];
        z=m[10]-m[8]*x-m[9]*y;
        if(!inside_sides(a,b,z,8.50f*display_x,14.95f*display_y) ||
           !inside_sides((1.f+tz)*a+tx*z,(1.f+tz)*b+ty*z,z,8.50f*display_x,14.95f*display_y))return 0;
    }
    return 1;
}
int shadow_frame_repair(ShadowFrameScene *repair,ShadowFrameDisplay *display,int repair_cast_changes)
{
    if(!offered || cpu_owner)return 0;
    unsigned actors=repair_cast_changes ? current.scene.actor_mask:0;
    int missing_actor=actors && !actor_front.location;
    if(actor_front.location)for(unsigned i=0;i<SHADOW_FRAME_ACTORS;i++)
        if((actors&(1u<<i)) && actor_front.shown.generation[i+1]!=current.generation[i+1])
            missing_actor=1;
    int missing_city=city_expected && !city_front.location;
    if(city_expected && city_front.location) {
        const ShadowCityVisibility *captured=&city_front.shown.scene.city;
        missing_city=!city_replay_covered(&city_front.shown,&current) ||
            (repair_cast_changes && current.scene.city.sectors!=captured->sectors);
        if(repair_cast_changes && captured->restricted)for(unsigned i=0;i<4;i++)
            if(display->city_sector_mask[i]&~captured->mask[i])missing_city=1;
    }
    if(!missing_city && !missing_actor)return 0;
    /* A camera change can expose geometry outside even an empty capture.
       Use current-camera city geometry before replaying valid actors. If a
       skater also needs rebuilding, keep the same source and stencil order. */
    *repair=current.scene;
    if(!city_expected)repair->city.sectors=0;
    display->city.count=0;
    if(missing_actor)display->actors.count=0;
    else repair->actor_mask=0;
    return 1;
}
void shadow_frame_trim(LevelShadow *s)
{
    if(cpu_owner==s)cpu_owner=NULL;
    if(allocation_failed==s)allocation_failed=NULL;
    if(owner!=s)return;
    forget_view();offered=0;
    if(ticket){trimming=1;collect();}
    else free_frame();
}
void shadow_frame_release(LevelShadow *s)
{
    if(cpu_owner==s)cpu_owner=NULL;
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
