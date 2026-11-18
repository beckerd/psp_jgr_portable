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
typedef struct {
    Capture shown;
    ShadowPacketView packets;
    unsigned location,last_submit,scheduled,capacity,failed_capacity,visible_actors;
    unsigned char *storage;
} Held;
static Capture current,pending;
static Held city_front,actor_front;
static unsigned ticket,discard,trimming,clock_frame,offered,missed,city_expected;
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
        w->city_done=!in->update_city;
        w->packet.separate_pieces=in->assets.city->placements!=0;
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
            if(w->city.placement<in->assets.city->placements)
                w->packet.sector=in->assets.placements[w->city.placement].sector;
            w->city_done=shadow_city_job_step(&w->city,&in->assets,&in->visibility,in->view,in->planes,capture,f);
            return 0;
        }
        /* Each layer has local indices, so it can be kept while the other
           is refreshed with a different camera or vertex count. */
        f->out.city_vertices=f->out.nv;f->out.city_indices=f->out.ni;
        f->out.city_clipped=f->out.clipped;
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
        discard=0;
        if(!owner || trimming)free_frame();
        return;
    }
    ShadowFramePackets *out=&frame->out;
    sceKernelDcacheInvalidateRange(out,offsetof(ShadowFramePackets,range));
    if(out->overflow || out->count>SHADOW_FRAME_PACKETS || out->nv>SHADOW_FRAME_VERTICES ||
       out->ni>SHADOW_FRAME_INDICES || out->city_packets>out->count ||
       out->city_vertices>out->nv || out->city_indices>out->ni || out->city_clipped>out->clipped) {
        stats.overflow++;return;
    }
    if(out->count) {
        sceKernelDcacheInvalidateRange(out->range,cache_bytes(out->count*sizeof *out->range));
        sceKernelDcacheInvalidateRange(out->vertices,cache_bytes(out->nv*sizeof *out->vertices));
        sceKernelDcacheInvalidateRange(out->indices,cache_bytes(out->ni*sizeof *out->indices));
    }
    unsigned age=clock_frame-pending.stamp;
    if(frame->in.update_city) {
        city_front.packets=shadow_city_packet_view(out);
        city_front.shown=pending;city_front.location=FRONT_WORKER;stats.city_ready++;
        if(age<=SHADOW_CITY_REFRESH_FRAMES)stats.city_ready_by_refresh++;
    }
    if(frame->in.update_actors) {
        actor_front.packets=shadow_actor_packet_view(out);
        actor_front.visible_actors=out->actor_mask;
        actor_front.shown=pending;actor_front.location=FRONT_WORKER;stats.actor_ready++;
        if(age<=SHADOW_ACTOR_REFRESH_FRAMES)stats.actor_ready_by_refresh++;
    }
    stats.ready++;
    if(age<=(frame->in.update_actors?SHADOW_ACTOR_REFRESH_FRAMES:SHADOW_CITY_REFRESH_FRAMES))stats.ready_by_refresh++;
    if(age>stats.max_ready_age)stats.max_ready_age=age;
}
/* Only the used part of each layer is preserved before loaning the single
   work buffer to another job. The GE owns a separate display-list copy. */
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
    v->range=(const void *)storage;v->vertices=(const void *)(storage+vertex_at);
    v->indices=(const void *)(storage+vertex_at+vertices);held->location=FRONT_COPY;
}
/* Under heap pressure keep active slices at the back of the worker arrays.
   Their order in all three arrays matches. Move the rightmost slice first,
   always towards higher addresses, so no live source can be overwritten. */
static void reserve_output(ShadowFrameInput *in)
{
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
        /* The six-byte ranges, 12-byte vertices, and two-byte indices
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
    offered=0;clock_frame++;
    if(ticket && clock_frame-pending.stamp>SHADOW_JOB_TIMEOUT_FRAMES) {
        cancel_pending();
        if(frame->in.update_city)city_front.scheduled=0;
        if(frame->in.update_actors)actor_front.scheduled=0;
    }
    expire_front(&city_front);expire_front(&actor_front);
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
ShadowFrameInput *shadow_frame_acquire(LevelShadow *s,const float view[16],const float projection[16],
                                       const float planes[6][4],const ShadowFrameScene *scene)
{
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
    int actors=refresh_due(&actor_front,scene->actor_mask!=0,SHADOW_ACTOR_REFRESH_FRAMES);
    if(ticket){stats.busy++;return NULL;}
    if(!city && !actors)return NULL;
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
    frame->in.update_city=city;frame->in.update_actors=actors;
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
        pending=current;discard=missed=0;stats.submitted++;
        if(in->update_city){city_front.last_submit=clock_frame;city_front.scheduled=1;stats.city_submitted++;}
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
    return 1;
}
int shadow_frame_result(ShadowFrameDisplay *display)
{
    if(!offered){forget_view();return 0;}
    collect();
    if(ticket && !discard && !missed){stats.late++;missed=1;}
    *display=(ShadowFrameDisplay){0};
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
