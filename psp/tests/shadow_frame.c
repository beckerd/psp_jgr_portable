/* Exercise the one-job ME scheduler with actual city and skater packets.
   Completion can be delayed across frame boundaries or cancelled in flight. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define sceKernelDcacheWritebackRange(a,b) ((void)(a),(void)(b))
#define sceKernelDcacheInvalidateRange(a,b) ((void)(a),(void)(b))
#define sceKernelDcacheWritebackInvalidateRange(a,b) ((void)(a),(void)(b))
#include "../src/shadow_frame.c"

static int available=1,status,cancelled;
static unsigned sequence;
int me_shadow_available(void){return available;}
unsigned me_shadow_begin_published(int (*step)(int),int arg)
{
    assert(!ticket && step==shadow_frame_step && arg==(int)(uintptr_t)frame);
    cancelled=0;status=-1;return ++sequence;
}
int me_shadow_poll(unsigned id){assert(id==sequence);return status;}
void me_shadow_cancel(unsigned id){assert(id==sequence);cancelled=1;}

static const float identity[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
static float view[16],projection[16]={1,0,0,0,0,1,0,0,0,0,-11.f/9.f,-20.f/9.f,0,0,-1,0};
static float planes[6][4];
static ShadowFrameScene scene;
static ShadowFrameDisplay display;
enum {CITY=1,ACTORS=2,BOTH=3};

static void start(LevelShadow *s,const char *city,const char *players)
{
    assert(!ticket && !frame && !owner);
    assert(!level_shadow_load(s,city,players,1));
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
    do {assert(++steps<1000);}while(!prepare_chunk(frame));
    status=1;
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
    assert(offer(s)==BOTH && !read_display());
    shadow_frame_tick();assert(!offer(s));finish();assert(read_display());
    shadow_frame_tick();view[3]=.25f;assert(offer(s)==ACTORS);unsigned late_id=ticket;
    for(unsigned age=0;age<3;age++) {
        scene.caster[0].position[0]+=.125f;
        if(age){shadow_frame_tick();assert(!offer(s));}
        assert(read_display() && displayed_sectors()==1 && shows_player() && ticket==late_id && !cancelled);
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
    assert(offer(s)==BOTH && !prepare_chunk(frame));
    assert(!read_display() && !cancelled);
    shadow_frame_tick();assert(!offer(s));finish();
    assert(read_display() && displayed_sectors()==1 && shows_player());
    shadow_frame_tick();assert(offer(s)==ACTORS);
    unsigned pending_id=ticket;assert(!prepare_chunk(frame));
    for(unsigned age=2;age<=SHADOW_MAX_AGE;age++) {
        if(age>2){shadow_frame_tick();assert(!offer(s));}
        assert(ticket==pending_id && cancelled==(age-2>SHADOW_JOB_TIMEOUT_FRAMES));
        assert(read_display() && displayed_sectors()==1 && shows_player());
    }
    shadow_frame_tick();assert(!offer(s) && !read_display() && ticket==pending_id);
    status=0;shadow_frame_tick();assert(offer(s)==BOTH);finish();
    assert(read_display() && displayed_sectors()==1 && shows_player());
    ShadowFrameStats counts;shadow_frame_stats(&counts);
    assert(counts.unavailable==1 && counts.max_age==SHADOW_MAX_AGE && counts.expired>=1 && counts.cancelled==1);
}

static void visibility_changes(LevelShadow *s)
{
    /* Three instances of the same mesh straddle adjacent city-sector lists.
       Both lists include sector 1, and sectors 0 and 2 are mutually exclusive. */
    ShadowCityHeader header=*s->city;header.placements=header.sectors=3;
    ShadowCityPlacement placements[3];
    for(unsigned i=0;i<3;i++) {
        placements[i]=s->placements[0];placements[i].sector=i;
        placements[i].matrix[3]+=(float)i-1.f;
    }
    s->city=&header;s->placements=placements;
    scene.city.sectors=3;scene.city.restricted=1;scene.city.mask[0]=3;
    assert(offer(s)==BOTH);finish();
    assert(read_display() && displayed_sectors()==3 && shows_player());
    shadow_frame_tick();scene.city.mask[0]=6;
    assert(offer(s)==ACTORS && read_display() && displayed_sectors()==2 && shows_player());
    finish();assert(read_display() && displayed_sectors()==2 && shows_player());
    shadow_frame_tick();assert(offer(s)==ACTORS);finish();
    assert(read_display() && displayed_sectors()==2 && shows_player());
    shadow_frame_tick();assert(offer(s)==BOTH);
    scene.caster[0].event++;shadow_frame_tick();assert(!offer(s));
    assert(read_display() && displayed_sectors()==2 && !shows_player());
    finish();assert(read_display() && displayed_sectors()==6 && !shows_player());
    shadow_frame_tick();assert(offer(s)==ACTORS);finish();
    assert(read_display() && displayed_sectors()==6 && shows_player());

    /* An all-hidden successful city refresh must clear that layer only. */
    scene.city.use_range=1;scene.city.radius=1.f;scene.city.eye[0]=1000.f;
    shadow_frame_tick();assert(offer(s)&CITY);finish();
    assert(read_display() && !display.city.count && !displayed_sectors() && shows_player());
    ShadowFrameStats counts;shadow_frame_stats(&counts);
    assert(counts.city_filtered>=1 && !counts.city_all_filtered);
    shadow_frame_release(s);
}
static void invalidation_and_retirement(LevelShadow *s)
{
    assert(offer(s)==BOTH);finish();assert(read_display());
    shadow_frame_tick();view[3]=200.f;assert(offer(s)==BOTH && !read_display());
    shadow_frame_tick();view[3]=0;assert(!offer(s) && cancelled && !read_display());
    status=0;shadow_frame_tick();assert(offer(s)==BOTH);finish();assert(read_display());
    shadow_frame_tick();projection[11]+=.1f;assert(offer(s)==BOTH && !read_display());
    projection[11]-=.1f;
    shadow_frame_release(s);
    assert(!s->city && retired.city && !owner && cancelled);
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
    shadow_frame_trim(s);assert(cancelled && s->city && frame);
    status=0;shadow_frame_tick();assert(!frame && s->city && !trimming);
}
int main(int argc,char **argv)
{
    assert(argc==3);
    LevelShadow s;
    start(&s,argv[1],argv[2]);independent_cadence(&s);shadow_frame_release(&s);
    start(&s,argv[1],argv[2]);late_refresh(&s);shadow_frame_release(&s);
    start(&s,argv[1],argv[2]);delayed_and_expired(&s);shadow_frame_release(&s);
    start(&s,argv[1],argv[2]);visibility_changes(&s);
    start(&s,argv[1],argv[2]);invalidation_and_retirement(&s);
    start(&s,argv[1],argv[2]);storage_and_overflow(&s);shadow_frame_release(&s);
    puts("Independent city/actor cadence, sector reuse, projection, overflow and ownership passed");
}
