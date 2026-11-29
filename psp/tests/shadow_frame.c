/* Step the game's queue producer and kernel consumer across render frames
   with real city and skater packet jobs. The host controls chunk timing. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define JGR_TEST_GFX 1
#define sceKernelDcacheWritebackRange(a,b) ((void)(a),(void)(b))
#define sceKernelDcacheInvalidateRange(a,b) ((void)(a),(void)(b))
#define sceKernelDcacheWritebackInvalidateRange(a,b) ((void)(a),(void)(b))
#include "../src/shadow_buffer.h"
static unsigned allocation_limit,allocation_calls;
static void *bounded_alloc(unsigned bytes)
{
    allocation_calls++;
    return allocation_limit && bytes>allocation_limit ? NULL:shadow_buffer_alloc(bytes);
}
#define shadow_buffer_alloc bounded_alloc
#include "../src/shadow_frame.c"
#undef shadow_buffer_alloc
#define JGR_ME_HOST_TEST 1
#include "../src/me_protocol.h"
#include "../src/me.h"
static JgrMeShared mailbox;
static volatile JgrMeShared *shared=&mailbox;
static int available=1,suspended,exiting;
static unsigned retained,foreground_chunks;
int me_available(void){return available;}
int me_fence(void){abort();}
int me_stop(void){abort();}
#define sceKernelDelayThread(us) abort()
#define sceKernelDcacheWritebackAll() ((void)0)
#include "../src/me_queue.inc"
static int foreground(int arg){(void)arg;assert(foreground_chunks);return --foreground_chunks==0;}
static int invoke(unsigned fn,unsigned arg)
{
    /* Mailbox fields are 32-bit on the PSP. Recover each host pointer
       after checking its published low bits. */
    if(fn==(unsigned)(uintptr_t)foreground)return foreground((int)arg);
    assert(fn==(unsigned)(uintptr_t)shadow_frame_step && arg==(unsigned)(uintptr_t)frame);
    return prepare_chunk(frame);
}
#define JGR_ME_WORK_CACHE() ((void)0)
#define JGR_ME_WORK_CLOCK sceKernelGetSystemTimeLow
#define JGR_ME_WORK_INVOKE invoke
#define JGR_ME_WORK_QUEUE(address) (background_queue)
#include "../src/me_work.h"
static void run_chunk(void){assert(jgr_me_work_step(shared,&retained)==2);}

static const float identity[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
static float view[16],projection[16]={1,0,0,0,0,1,0,0,0,0,-11.f/9.f,-20.f/9.f,0,0,-1,0};
static float planes[6][4];
static ShadowFrameScene scene;
static ShadowFrameDisplay display;
enum {CITY=1,ACTORS=2,BOTH=3};

/* Simulate GE dereferencing its old frame only at the natural fence,
   while the worker may still finish the current capture. */
static ShadowPacketView gpu_layers[2];
static unsigned gpu_hash[2],gpu_fences;
static unsigned geometry_hash(const ShadowPacketView *v)
{
    unsigned h=2166136261u;
    const unsigned char *pos=(const unsigned char *)v->vertices;
    for(unsigned i=0;i<v->nv*sizeof *v->vertices;i++)h=(h^pos[i])*16777619u;
    for(unsigned i=0;i<v->ni;i++)h=(h^v->indices[i])*16777619u;
    return h;
}
void gfx_wait_idle(void)
{
    for(unsigned i=0;i<2;i++)assert(geometry_hash(gpu_layers+i)==gpu_hash[i]);
    gpu_fences++;
}
static void pin_for_ge(void)
{
    shadow_frame_pin_display(&display);assert(display.ge_pinned);
    gpu_layers[0]=display.city;gpu_layers[1]=display.actors;
    for(unsigned i=0;i<2;i++)gpu_hash[i]=geometry_hash(gpu_layers+i);
}

static void start(LevelShadow *s,const char *city,const char *players)
{
    assert(!ticket && !frame && !owner);
    assert(!level_shadow_load_reference(s,city,players,1,1));
    assert(s->dense_city_models[0]&1u);
    shadow_frame_publish_assets(s);
    scene=(ShadowFrameScene){.city={.sectors=1},.scene=-1,.actor_mask=1};
    memcpy(view,identity,sizeof view);
    shadow_frame_tick();
    ShadowFrameStats previous;shadow_frame_stats(&previous);
}
static unsigned offer(LevelShadow *s)
{
    ShadowFrameInput *in=shadow_frame_acquire(s,view,projection,planes,&scene);
    if(!in)return 0;
    unsigned mask=(in->update_city?CITY:0) | (in->update_actors?ACTORS:0);
    if(in->update_actors && (scene.actor_mask&1u)) {
        ShadowActorInput *actor=&in->actor[0];
        actor->model=actor->overlay_bones=0;actor->bones=1;
        memcpy(actor->root,identity,sizeof actor->root);
        actor->root[3]=scene.caster[0].position[0];
        actor->pose[0]=(CharPose){0};
        in->slot[0]=0;in->actors=1;
    }
    shadow_frame_submit(in);
    return mask;
}
static void finish(void)
{
    assert(ticket);
    unsigned steps=0;
    while(background_queue->shadow.state==JGR_ME_QUEUE_PENDING) {
        assert(++steps<1000);
        run_chunk();
    }
}
static void check_packets(const ShadowPacketView *v,int city)
{
    unsigned end=0;
    for(unsigned i=0;i<v->count;i++) {
        const ShadowFrameRange *range=v->range+i;
        assert(range->first==end && range->count>0 && range->count%3==0);
        assert(city ? range->caster==0 : range->caster>0 && range->caster<=SHADOW_FRAME_ACTORS);
        end+=range->count;
    }
    assert(end==v->ni);
    for(unsigned i=0;i<end;i++)assert(v->indices[i]<v->nv);
}
static int read_display(void)
{
    memset(&display,0,sizeof display);
    int result=shadow_frame_result(&display);
    if(result){check_packets(&display.city,1);check_packets(&display.actors,0);}
    return result;
}
static unsigned displayed_sectors(void)
{
    unsigned sectors=0;
    for(unsigned i=0;i<display.city.count;i++) {
        const ShadowFrameRange *r=display.city.range+i;
        assert(!r->caster && r->sector<32);
        sectors|=display.city_sector_mask[0] & (1u<<r->sector);
    }
    return sectors;
}
static int shows_player(void)
{return (display.caster_mask&2u) && display.actors.count && display.actors.range[0].caster==1;}

/* Project a held triangle after a 3.4-degree yaw. A vertex beyond the
   GE coordinate limit discards the entire primitive, including the
   interior sample at NDC (.5,-.07). All three depths clear the near plane. */
static void count_turn_sample(void *context,const float triangle[3][3])
{
    float p[3][2],s=sinf(.06f),c=cosf(.06f);
    for(unsigned i=0;i<3;i++) {
        const float *v=triangle[i];
        float w=-s*v[0]-c*v[2];
        assert(w>1.f);
        p[i][0]=(c*v[0]-s*v[2])/w;
        p[i][1]=v[1]/w;
        float x=2048+240*p[i][0],y=2048-136*p[i][1];
        if(x<0 || x>4095.96875f || y<0 || y>4095.96875f)return;
    }
    unsigned positive=0;
    for(unsigned i=0;i<3;i++) {
        const float *a=p[i],*b=p[(i+1)%3];
        positive+=(b[0]-a[0])*(-.07f-a[1])>(b[1]-a[1])*(.5f-a[0]);
    }
    if(!positive || positive==3)(*(unsigned *)context)++;
}
static void city_turn(LevelShadow *s,unsigned stage)
{
    const float triangle[3][3]={{0,1,-7},{0,-2,-7},{17,-1.2f,-3}};
    ShadowClip original;
    shadow_clip_frame_setup(&original,projection);
    unsigned samples=0;
    shadow_clip_triangle(&original,triangle,count_turn_sample,&samples);
    assert(!samples);

    ShadowCityHeader city=*s->city;
    city.stage=stage;
    assert(offer(s)==BOTH);
    frame->in.assets.city=&city;
    run_chunk();
    assert(frame->work.phase==1);
    const ShadowClip *clip=&frame->work.packet.clip;
    assert(!memcmp(&clip->p[4],&original.p[4],2*sizeof clip->p[0]));
    shadow_clip_triangle(clip,triangle,count_turn_sample,&samples);
    assert(samples==1);
    finish();
    assert(!memcmp(clip,&original,sizeof original));
    assert(read_display() && shows_player());
    shadow_frame_release(s);
}

static void turn_view(float angle,float forward)
{
    memcpy(view,identity,sizeof view);
    view[0]=view[10]=cosf(angle);
    view[2]=sinf(angle);view[8]=-view[2];
    view[11]=forward;
}
static void held_city_coverage(LevelShadow *s)
{
    ShadowFrameScene repair;
    assert(offer(s)==BOTH);
    assert(!read_display() && shadow_frame_repair(&repair,&display,0));
    assert(repair.city.sectors==1 && !repair.actor_mask);
    finish();assert(read_display() && shows_player());
    assert(!shadow_frame_repair(&repair,&display,0));
    shadow_frame_tick();turn_view(.08f,.08f);
    assert(offer(s)==ACTORS);finish();
    assert(read_display() && !shadow_frame_repair(&repair,&display,0));
    shadow_frame_tick();turn_view(.55f,0);
    assert(offer(s)==ACTORS);finish();assert(read_display());
    assert(shadow_frame_repair(&repair,&display,0));
    assert(repair.city.sectors==1 && !repair.actor_mask && !display.city.count && shows_player());
    /* An unchanged heading can still move saved side vertices outside the
       hardware XY range at the current near plane. */
    Capture origin={0},moving={0};
    memcpy(origin.view,identity,sizeof view);memcpy(origin.projection,projection,sizeof projection);
    moving=origin;moving.view[11]=4.f;
    assert(!city_replay_covered(&origin,&moving));
    /* A change of lens can expose the discarded edge at a stationary eye. */
    moving=origin;moving.projection[0]*=.4f;
    assert(!city_replay_covered(&origin,&moving));
    shadow_frame_tick();turn_view(0,0);
    assert(offer(s)==BOTH);finish();assert(read_display());
    assert(!shadow_frame_repair(&repair,&display,0) && shows_player());
    shadow_frame_release(s);
}
static void inside_packet_steps(void)
{
    ShadowFramePackets out;
    ShadowPacketBuilder builder;
    const float v[3][3]={{-1,-1,-4},{1,-1,-4},{0,1,-4}};
    uint16_t indices[144];
    for(unsigned i=0;i<144;i++)indices[i]=2-i%3;
    for(unsigned actor=0;actor<=1;actor++) {
        shadow_packet_begin(&builder,&out,projection);
        builder.closed_city=1;
        shadow_packet_source(&builder,&out,actor,actor?SHADOW_CITY_MAX_PLACEMENTS:0,0,v,3,indices,144);
        shadow_packet_step(&builder,&out);
        assert(out.ni==(actor?48:96) && out.nv==3);
        while(builder.count)shadow_packet_step(&builder,&out);
        assert(!out.overflow && out.count==1 && out.range[0].count==144);
        assert(!!out.range[0].closed==!actor);
        for(unsigned i=0;i<144;i++)assert(!memcmp(out.vertices[out.indices[i]],v[indices[i]],sizeof *v));
    }
    /* A tight allocation must retain exactly the complete triangle prefix. */
    shadow_packet_begin(&builder,&out,projection);builder.dense_city_indices=144;
    out.max_vertices=3;out.max_indices=95;
    shadow_packet_source(&builder,&out,0,0,0,v,3,indices,144);
    shadow_packet_step(&builder,&out);
    assert(out.overflow && out.ni==93 && out.nv==3);

    /* The first slice need not reference every vertex. Two placements
       must have independent bases, even with a nontrivial index order. */
    shadow_packet_begin(&builder,&out,projection);builder.dense_city_indices=6;
    const float quad[4][3]={{-1,-1,-4},{1,-1,-4},{-1,1,-4},{1,1,-4}};
    const uint16_t split[]={2,0,1,1,3,2};
    for(unsigned group=0;group<2;group++) {
        for(unsigned k=0;k<2;k++) {
            shadow_packet_source(&builder,&out,0,group,k,quad,4,split+3*k,3);
            assert(builder.city_indices==split+3*k);
            while(builder.count)shadow_packet_step(&builder,&out);
        }
    }
    assert(!out.overflow && out.count==2 && out.nv==8 && out.ni==12);
    for(unsigned i=0;i<12;i++)assert(out.indices[i]==split[i%6]+4*(i/6));
    /* Models with unused vertices take the sparse path. */
    shadow_packet_begin(&builder,&out,projection);
    shadow_packet_source(&builder,&out,0,0,0,quad,4,split,3);
    while(builder.count)shadow_packet_step(&builder,&out);
    assert(!out.overflow && out.nv==3 && out.ni==3);
}

static void independent_cadence(LevelShadow *s)
{
    unsigned actors=0,city=0,jobs=0;
    clock_frame=UINT32_MAX-25;
    for(unsigned i=0;i<600;i++) {
        shadow_frame_tick();
        view[3]=.01f*(int)(i%12);
        scene.caster[0].position[0]=.015f*(int)(i%12);
        unsigned due=offer(s);
        assert(due==(i%3==0?BOTH:ACTORS));
        finish();jobs++;
        city+=(due&CITY)!=0;actors+=(due&ACTORS)!=0;
        assert(read_display() && displayed_sectors()==1 && shows_player());
        unsigned city_frame=i-i%3;
        float city_x=display.city_view?display.city_view[3]:view[3];
        float actor_x=display.actor_view?display.actor_view[3]:view[3];
        assert(city_x==.01f*(int)(city_frame%12) && actor_x==view[3]);
        assert(!display.actor_delta[0][0]);
    }
    assert(city==200 && actors==600 && jobs==600);
    ShadowFrameStats counts;shadow_frame_stats(&counts);
    assert(counts.submitted==jobs && counts.ready==jobs && !counts.overflow && !counts.blank);
    assert(counts.city_submitted==city && counts.city_ready==city && counts.city_ready_by_refresh==city);
    assert(counts.actor_submitted==actors && counts.actor_ready==actors && counts.actor_ready_by_refresh==actors);
    assert(counts.actor_draw_age0==600 && !counts.actor_draw_age1 && !counts.actor_draw_age2plus && !counts.actor_draw_max_age);

    scene.actor_mask=0;
    for(unsigned i=0;i<6;i++) {
        shadow_frame_tick();
        view[3]+=.01f;
        assert(offer(s)==(i%3==0?CITY:0));
        if(i%3==0)finish();
        assert(read_display() && displayed_sectors()==1 && !shows_player());
    }
    shadow_frame_stats(&counts);
    assert(counts.city_submitted==2 && counts.city_ready==2 && !counts.actor_submitted);
    assert(!counts.actor_blank && !counts.actor_draw_age0 && !counts.actor_draw_age1 && !counts.actor_draw_age2plus);
}

static void late_refresh(LevelShadow *s)
{
    ShadowFrameScene repair;
    assert(offer(s)==BOTH && !read_display());
    assert(shadow_frame_repair(&repair,&display,1) && repair.actor_mask==1 && repair.city.sectors==1);
    shadow_frame_tick();assert(!offer(s));finish();assert(read_display());
    shadow_frame_tick();view[3]=.25f;assert(offer(s)==ACTORS);unsigned late_id=ticket;
    for(unsigned age=0;age<3;age++) {
        scene.caster[0].position[0]+=.125f;
        if(age){shadow_frame_tick();assert(!offer(s));}
        assert(read_display() && displayed_sectors()==1 && shows_player() && ticket==late_id && !background_queue->shadow.cancel);
        assert(!shadow_frame_repair(&repair,&display,1));
        if(age)assert(display.actor_delta[0][0]==scene.caster[0].position[0]);
    }
    /* A five-frame-old city must survive the actor-only completion until
       the new combined result arrives. Retire the old job before reusing its slot. */
    shadow_frame_tick();view[3]=.75f;finish();assert(offer(s)==BOTH && ticket!=late_id);
    assert(read_display() && display.city_view[3]==0.f && display.actor_view[3]==.25f);
    finish();assert(read_display());
    ShadowFrameStats counts;shadow_frame_stats(&counts);
    assert(counts.ready==3 && counts.max_ready_age==3);
    assert(counts.city_ready_by_refresh==2 && counts.city_ready==2);
    assert(counts.actor_ready_by_refresh==2 && counts.actor_ready==3);
    assert(counts.actor_draw_age0==1 && counts.actor_draw_age1==1 && counts.actor_draw_age2plus==4 && counts.actor_draw_max_age==4);
}

static void delayed_and_expired(LevelShadow *s)
{
    available=0;assert(!offer(s));available=1;
    assert(offer(s)==BOTH);run_chunk();
    assert(!read_display() && !background_queue->shadow.cancel);
    shadow_frame_tick();assert(!offer(s));finish();
    assert(read_display() && displayed_sectors()==1 && shows_player());
    shadow_frame_tick();assert(offer(s)==ACTORS);
    unsigned pending_id=ticket;run_chunk();
    /* Priority work can monopolize the actual ME consumer even while it
       is stepping every frame. The actor timeout waits for acknowledgement. */
    foreground_chunks=SHADOW_MAX_AGE+5;
    unsigned priority=me_queue_begin(foreground,0);
    assert(priority);
    for(unsigned age=2;age<=SHADOW_MAX_AGE;age++) {
        if(age>2){shadow_frame_tick();assert(!offer(s));}
        run_chunk();
        assert(ticket==pending_id && background_queue->shadow.cancel==(age-2>SHADOW_JOB_TIMEOUT_FRAMES));
        assert(read_display() && displayed_sectors()==1 && shows_player());
    }
    shadow_frame_tick();assert(!offer(s) && read_display() && ticket==pending_id);
    assert(displayed_sectors()==1 && !shows_player());
    while(foreground_chunks)run_chunk();
    unsigned chunks,ticks,maximum;
    assert(me_queue_poll(priority,&chunks,&ticks,&maximum)==1 && chunks==SHADOW_MAX_AGE+5);
    finish();shadow_frame_tick();assert(offer(s)==ACTORS);finish();
    assert(read_display() && displayed_sectors()==1 && shows_player());
    ShadowFrameStats counts;shadow_frame_stats(&counts);
    assert(counts.unavailable==1 && counts.max_age==SHADOW_MAX_AGE && counts.expired>=1 && counts.cancelled==1);
}

static void stationary_city(LevelShadow *s)
{
    assert(offer(s)==BOTH);finish();
    assert(read_display() && displayed_sectors()==1 && shows_player());
    assert(!display.city_windings && !display.city_order);
    unsigned nv=display.city.nv,ni=display.city.ni;
    float vertices[SHADOW_FRAME_VERTICES][3];
    uint16_t indices[SHADOW_FRAME_INDICES];
    memcpy(vertices,display.city.vertices,nv*sizeof *vertices);
    memcpy(indices,display.city.indices,ni*sizeof *indices);
    /* Exercise the in-place tail used when separate layer storage cannot
       be allocated. The actor worker keeps writing its prefix every frame. */
    city_front.failed_capacity=actor_front.failed_capacity=1;
    for(unsigned i=0;i<120;i++) {
        shadow_frame_tick();scene.caster[0].position[0]=.1f*(i%7);
        assert(offer(s)==ACTORS);run_chunk();
        assert(read_display() && displayed_sectors()==1);
        finish();assert(read_display() && shows_player());
        assert(!display.city_windings && !display.city_order);
        assert(display.city.nv==nv && display.city.ni==ni);
        assert(!memcmp(vertices,display.city.vertices,nv*sizeof *vertices));
        assert(!memcmp(indices,display.city.indices,ni*sizeof *indices));
    }
    ShadowFrameStats counts;shadow_frame_stats(&counts);
    assert(counts.city_submitted==1 && counts.actor_ready==121 && counts.storage_limited==120);
    assert(!counts.city_blank && !counts.expired && !counts.overflow);

    /* A distinct frustum at the same camera can legitimately exclude
       everything. Keep its completed empty result, then restore visibility. */
    scene.actor_mask=0;planes[0][3]=-100000.f;
    shadow_frame_tick();assert(offer(s)==CITY);finish();assert(!read_display());
    for(unsigned i=0;i<SHADOW_MAX_AGE+1;i++) {
        shadow_frame_tick();assert(!offer(s) && !read_display());
    }
    planes[0][3]=0;
    shadow_frame_tick();assert(offer(s)==CITY);finish();assert(read_display() && displayed_sectors()==1);
    /* A tint or pose change does not affect the static volume. A changed
       clipping camera still ages out if the producer goes offline. */
    available=0;
    for(unsigned i=1;i<=SHADOW_MAX_AGE+1;i++) {
        view[3]+=.01f;
        shadow_frame_tick();assert(!offer(s));
        assert(read_display()==(i<=SHADOW_MAX_AGE));
    }
    available=1;
    shadow_frame_stats(&counts);
    assert(counts.city_ready==2 && counts.city_blank==1 && counts.expired==1);
}

static void deadline_completion(LevelShadow *s)
{
    assert(offer(s)==BOTH);
    for(unsigned i=0;i<SHADOW_JOB_TIMEOUT_FRAMES;i++) {
        shadow_frame_tick();assert(!offer(s) && !read_display());
    }
    /* The worker completes just after the last poll, before the timeout
       tick. The published packet already belongs to the consumer. */
    finish();shadow_frame_tick();assert(offer(s)==ACTORS);
    assert(read_display() && displayed_sectors()==1 && shows_player());
    finish();assert(read_display());
    ShadowFrameStats counts;shadow_frame_stats(&counts);
    assert(!counts.cancelled && counts.city_ready==1 && counts.max_ready_age==SHADOW_JOB_TIMEOUT_FRAMES+1);
}

static void optional_city_work(LevelShadow *s)
{
    scene.actor_mask=0;
    for(unsigned i=0;i<=16;i++) {
        shadow_frame_tick();view[3]+=.05f;
        if(i==16)scene.scene++;
        ShadowFrameInput *in=shadow_frame_acquire(s,view,projection,planes,&scene);
        if(i%3==0 || i==16) {
            assert(in && in->update_city);
            in->partition_city=1;shadow_frame_submit(in);
            /* Two timely captures qualify the third. Hold it for two
               frames to clear admission, then warm up again. */
            assert(in->partition_city==(i==6 || i==15));
            if(i!=6)finish();
        } else {
            assert(!in);
            if(i==8)finish();
        }
        assert(read_display() && displayed_sectors()==1);
    }
}

static void city_copy_ownership(LevelShadow *s)
{
    assert(offer(s)==BOTH);finish();
    assert(read_display() && !display.city_order && !display.city_windings);
    shadow_frame_tick();assert(offer(s)==ACTORS);run_chunk();
    assert(read_display() && display.city_order==display.city.indices && display.city_windings);
    assert(!display.city_windings->count);
    uint16_t *owned=display.city_order;
    display.city_windings->count=1;
    shadow_frame_tick();view[3]+=.05f;assert(!offer(s));
    assert(read_display() && display.city_order==owned && display.city_windings->count==1);
    finish();assert(read_display() && display.city_windings->count==1);
    shadow_frame_tick();assert(offer(s)==BOTH);run_chunk();
    assert(read_display() && display.city_order==owned && display.city_windings->count==1);
    finish();assert(read_display() && !display.city_order && !display.city_windings);
    shadow_frame_tick();assert(offer(s)==ACTORS);
    assert(read_display() && display.city_order==display.city.indices && display.city_windings);
    assert(!display.city_windings->count);
    /* Change scene before the actor job returns. The previous copy must
       disappear even while the worker still owns its borrowed buffers. */
    scene.scene++;
    shadow_frame_tick();assert(!offer(s) && !read_display());
    assert(!display.city_windings && !display.city_order && background_queue->shadow.cancel);
    finish();shadow_frame_tick();assert(offer(s)==BOTH);finish();
    assert(read_display() && !display.city_windings && !display.city_order);
}

static void visibility_changes(LevelShadow *s)
{
    ShadowFrameScene repair;
    /* Three instances of the same mesh straddle adjacent city-sector lists.
       Both lists include sector 1, and sectors 0 and 2 are mutually exclusive. */
    ShadowCityHeader header=*s->city;header.placements=header.sectors=3;
    ShadowCityPlacement placements[3];
    for(unsigned i=0;i<3;i++) {
        placements[i]=s->placements[0];placements[i].sector=i;
        placements[i].matrix[3]+=(float)i-1.f;
    }
    free(s->city_prepared);s->city_prepared=NULL;
    s->city=&header;s->placements=placements;
    scene.city.sectors=3;scene.city.restricted=1;scene.city.mask[0]=3;
    assert(offer(s)==BOTH);finish();
    assert(read_display() && displayed_sectors()==3 && shows_player());
    shadow_frame_tick();scene.city.mask[0]=6;
    assert(offer(s)==ACTORS && read_display() && displayed_sectors()==2 && shows_player());
    assert(shadow_frame_repair(&repair,&display,1));
    assert(!repair.actor_mask && repair.city.mask[0]==6 && !display.city.count && shows_player());
    finish();assert(read_display() && displayed_sectors()==2 && shows_player());
    shadow_frame_tick();assert(offer(s)==ACTORS);finish();
    assert(read_display() && displayed_sectors()==2 && shows_player());
    shadow_frame_tick();assert(offer(s)==BOTH);
    scene.caster[0].event++;shadow_frame_tick();assert(!offer(s));
    assert(read_display() && displayed_sectors()==2 && !shows_player());
    finish();assert(read_display() && displayed_sectors()==6 && !shows_player());
    assert(shadow_frame_repair(&repair,&display,1) && repair.actor_mask==1 && !display.city.count && !display.actors.count);
    shadow_frame_tick();assert(offer(s)==ACTORS);finish();
    assert(read_display() && displayed_sectors()==6 && shows_player());

    /* An all-hidden successful city refresh must clear that layer only. */
    scene.city.use_range=1;scene.city.radius=1.f;scene.city.eye[0]=1000.f;
    shadow_frame_tick();assert(offer(s)&CITY);finish();
    assert(read_display() && !display.city.count && !displayed_sectors() && shows_player());
    assert(!shadow_frame_repair(&repair,&display,1)); /* completed, authentically empty city output */
    ShadowFrameStats counts;shadow_frame_stats(&counts);
    assert(counts.city_filtered>=1 && !counts.city_all_filtered);
    shadow_frame_release(s);
}
static void invalidation_and_retirement(LevelShadow *s)
{
    ShadowFrameScene repair;
    assert(offer(s)==BOTH);finish();assert(read_display());
    shadow_frame_tick();view[3]=200.f;assert(offer(s)==BOTH && !read_display());
    assert(shadow_frame_repair(&repair,&display,1) && !memcmp(&repair,&scene,sizeof scene));
    shadow_frame_tick();view[3]=0;assert(!offer(s) && background_queue->shadow.cancel && !read_display());
    finish();shadow_frame_tick();assert(offer(s)==BOTH);finish();assert(read_display());
    shadow_frame_tick();projection[11]+=.1f;assert(offer(s)==BOTH && !read_display());
    projection[11]-=.1f;
    shadow_frame_release(s);
    assert(!s->city && retired.city && !owner && background_queue->shadow.cancel);
    finish();shadow_frame_tick();assert(!retired.city && !frame && !ticket);
}
static void storage_and_overflow(LevelShadow *s)
{
    assert(offer(s)==BOTH);finish();assert(read_display());
    unsigned city_count=display.city.count,actor_count=display.actors.count;
    float city_vertices[SHADOW_FRAME_VERTICES][3],actor_vertices[SHADOW_FRAME_VERTICES][3];
    size_t city_bytes=display.city.nv*sizeof *city_vertices,actor_bytes=display.actors.nv*sizeof *actor_vertices;
    memcpy(city_vertices,display.city.vertices,city_bytes);memcpy(actor_vertices,display.actors.vertices,actor_bytes);
    city_front.failed_capacity=actor_front.failed_capacity=1;
    scene.caster[0].position[0]=.5f;view[3]=1.f;
    shadow_frame_tick();assert(offer(s)==ACTORS);
    assert(read_display() && displayed_sectors() && shows_player());
    shadow_frame_tick();assert(!offer(s));
    finish(); /* The completed write must not overlap either held layer. */
    assert(!memcmp(display.city.vertices,city_vertices,city_bytes) && !memcmp(display.actors.vertices,actor_vertices,actor_bytes));
    frame->out.overflow=1;
    assert(read_display() && display.city.count==city_count && display.actors.count==actor_count);
    assert(!memcmp(display.city.vertices,city_vertices,city_bytes) && !memcmp(display.actors.vertices,actor_vertices,actor_bytes));
    shadow_frame_tick();assert(offer(s)&CITY);finish();
    assert(read_display() && displayed_sectors() && shows_player());
    ShadowFrameStats counts;shadow_frame_stats(&counts);
    assert(counts.overflow==1 && counts.storage_limited>=1);

    /* A render skipped altogether invalidates its cached view. */
    shadow_frame_tick();shadow_frame_tick();assert(offer(s)==BOTH && !read_display());
    shadow_frame_trim(s);assert(background_queue->shadow.cancel && s->city && frame);
    finish();shadow_frame_tick();assert(!frame && s->city && !trimming);
}
static void workspace_fallback(LevelShadow *s)
{
    shadow_frame_reserve(s);
    assert(frame && owner==s && !ticket && !shadow_frame_cpu_required());
    assert(offer(s)==BOTH);finish();assert(read_display());
    shadow_frame_trim(s);
    assert(!frame && !owner);

    /* A new lesson can have ample total free space in small pieces. */
    allocation_limit=95000;
    unsigned calls=allocation_calls;
    shadow_frame_reserve(s);
    assert(!frame && !allocation_failed && allocation_calls==calls+1);
    for(unsigned i=0;i<4;i++) {
        shadow_frame_tick();
        assert(!shadow_frame_cpu_required());
        assert(!offer(s) && !ticket && allocation_calls==calls+2);
        const ShadowFrameScene *cpu=shadow_frame_cpu_required();
        assert(cpu && !memcmp(cpu,&scene,sizeof scene));
    }
    scene.actor_mask=0;scene.city.restricted=1;
    shadow_frame_tick();assert(!offer(s) && !shadow_frame_cpu_required());
    scene.actor_mask=1;scene.city.restricted=0;
    shadow_frame_tick();assert(!offer(s) && shadow_frame_cpu_required());
    shadow_frame_trim(s);assert(!shadow_frame_cpu_required());

    /* Offline has the same direct result even without a preallocation.
       On rearm, an unfinished ticket must use only the async draw path. */
    allocation_limit=0;available=0;
    shadow_frame_tick();assert(!offer(s) && shadow_frame_cpu_required());
    shadow_frame_trim(s);assert(!shadow_frame_cpu_required());
    available=1;
    shadow_frame_tick();assert(offer(s)==BOTH && !shadow_frame_cpu_required() && ticket);
    shadow_frame_tick();assert(!offer(s) && !shadow_frame_cpu_required() && ticket);
    finish();assert(read_display() && displayed_sectors()==1 && shows_player());
    shadow_frame_trim(s);available=0;
    shadow_frame_tick();assert(!offer(s) && shadow_frame_cpu_required());
    shadow_frame_release(s);assert(!shadow_frame_cpu_required() && !s->city);
    available=1;
}
static void ge_ownership(LevelShadow *s,int fragmented)
{
    assert(offer(s)==BOTH);finish();assert(read_display());pin_for_ge();
    unsigned before=gpu_fences;
    if(fragmented)city_front.failed_capacity=actor_front.failed_capacity=1;
    /* A new actor job must fence before moving/publishing its old output. */
    shadow_frame_tick();view[3]=.125f;assert(offer(s)==ACTORS && gpu_fences==before+1);
    assert(read_display() && city_front.location==(fragmented ? FRONT_TAIL:FRONT_COPY));
    pin_for_ge();finish();assert(read_display()); /* completing work may overlap a GE read */
    assert(gpu_fences==before+1);shadow_frame_release(s);
    assert(gpu_fences==before+2 && !ge_pinned);
}
int main(int argc,char **argv)
{
    assert(argc==4);
    inside_packet_steps();
    assert(!me_shadow_available());
    jgr_me_work_step(shared,&retained);
    assert(me_shadow_available());
    LevelShadow s;
    assert(!level_shadow_load_reference(&s,argv[3],argv[2],1,1));
    assert(!s.dense_city_models[0]);level_shadow_free(&s);
    start(&s,argv[1],argv[2]);city_turn(&s,1);
    start(&s,argv[1],argv[2]);city_turn(&s,2);
    start(&s,argv[1],argv[2]);city_turn(&s,5);
    start(&s,argv[1],argv[2]);held_city_coverage(&s);
    start(&s,argv[1],argv[2]);ge_ownership(&s,0);
    start(&s,argv[1],argv[2]);ge_ownership(&s,1);
    start(&s,argv[1],argv[2]);workspace_fallback(&s);
    start(&s,argv[1],argv[2]);independent_cadence(&s);shadow_frame_release(&s);
    start(&s,argv[1],argv[2]);late_refresh(&s);shadow_frame_release(&s);
    start(&s,argv[1],argv[2]);delayed_and_expired(&s);shadow_frame_release(&s);
    start(&s,argv[1],argv[2]);stationary_city(&s);shadow_frame_release(&s);
    start(&s,argv[1],argv[2]);deadline_completion(&s);shadow_frame_release(&s);
    start(&s,argv[1],argv[2]);optional_city_work(&s);shadow_frame_release(&s);
    start(&s,argv[1],argv[2]);city_copy_ownership(&s);shadow_frame_release(&s);
    start(&s,argv[1],argv[2]);visibility_changes(&s);
    start(&s,argv[1],argv[2]);invalidation_and_retirement(&s);
    start(&s,argv[1],argv[2]);storage_and_overflow(&s);shadow_frame_release(&s);
    puts("Independent city/actor cadence, sector reuse, projection, overflow and ownership passed");
}
