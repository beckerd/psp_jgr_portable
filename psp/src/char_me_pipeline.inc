/* Two persistent visual snapshots. Worker ownership is independent of the GU
   arena; only completed results from the preceding rendered frame may draw.
   Gameplay consumers keep their own current-tick state. */
#include "ped_render_job.h"
#include "actor_render_job.h"
#if defined(__PSP__) || defined(JGR_TEST_VISUAL_PIPELINE)
#include "me.h"
#include "me_queue.h"
#endif
typedef struct {
    PedMeJob ped;
    ActorMeJob actor __attribute__((aligned(64)));
    /* CPU metadata must never share a worker-written cache line. */
    unsigned epoch,used,published,capacity,ped_ticket,actor_ticket,ped_ready,actor_ready;
    unsigned ped_count,actor_count;
    unsigned char *memory;
    const void *ped_identity[PED_ME_MAX_ACTORS],*actor_identity[ACTOR_ME_MAX_ACTORS];
    unsigned char pins[GE_PACKET_PAGES];
} __attribute__((aligned(64))) MeVisualSlot;
static struct {
    void *allocation;MeVisualSlot *slot[2];
    unsigned active,bytes,epoch;int write;
    unsigned totals[7]; /* ped/actor queued, ped/actor drawn, misses, cancels, busy */
} me_visual;
static unsigned visual_round(unsigned n){return (n+63u)&~63u;}
static void visual_poll(MeVisualSlot *s)
{
#if defined(__PSP__) || defined(JGR_TEST_VISUAL_PIPELINE)
    unsigned chunks,ticks,maximum;
    if(s->ped_ticket) {
        int r=me_queue_poll(s->ped_ticket,&chunks,&ticks,&maximum);
        if(r>=0) {
            s->ped_ticket=0;s->ped_ready=r==1;
            sceKernelDcacheInvalidateRange(&s->ped,ped_render_job_header_bytes(s->ped_count));
        }
    }
    if(s->actor_ticket) {
        int r=me_queue_poll(s->actor_ticket,&chunks,&ticks,&maximum);
        if(r>=0) {
            s->actor_ticket=0;s->actor_ready=r==1;
            sceKernelDcacheInvalidateRange(&s->actor,sizeof s->actor);
            if(r)for(unsigned i=0;i<s->actor_count;i++) {
                const ActorMeEntry *e=s->actor.entry+i;
                sceKernelDcacheInvalidateRange(e->mats,e->bank->chars[e->model].nbones*64u);
            }
        }
    }
#else
    (void)s;
#endif
}
static void visual_cancel(MeVisualSlot *s)
{
#if defined(__PSP__) || defined(JGR_TEST_VISUAL_PIPELINE)
    if(s->ped_ticket){me_queue_cancel(s->ped_ticket);me_visual.totals[5]++;}
    if(s->actor_ticket){me_queue_cancel(s->actor_ticket);me_visual.totals[5]++;}
#else
    (void)s;
#endif
}
static void visual_fence(void)
{
    for(unsigned i=0;i<2;i++)if(me_visual.slot[i]) {
        MeVisualSlot *s=me_visual.slot[i];visual_cancel(s);
#if defined(__PSP__) || defined(JGR_TEST_VISUAL_PIPELINE)
        unsigned a,b,c;
        if(s->ped_ticket)while(me_queue_wait(s->ped_ticket,&a,&b,&c)<0)sceKernelDelayThread(1000);
        if(s->actor_ticket)while(me_queue_wait(s->actor_ticket,&a,&b,&c)<0)sceKernelDelayThread(1000);
        sceKernelDcacheInvalidateRange(&s->ped,sizeof s->ped);
        sceKernelDcacheInvalidateRange(&s->actor,sizeof s->actor);
#endif
        s->ped_ticket=s->actor_ticket=s->ped_ready=s->actor_ready=0;s->epoch=0;
        memset(s->pins,0,sizeof s->pins);
    }
    me_visual.write=-1;
}
void chars_me_pipeline_close(void)
{
    if(!me_visual.active)return;
    gfx_wait_idle();visual_fence();free(me_visual.allocation);
    me_visual.allocation=NULL;me_visual.slot[0]=me_visual.slot[1]=NULL;
    me_visual.active=me_visual.bytes=0;
}
unsigned chars_me_pipeline_open(unsigned bytes)
{
    chars_me_pipeline_close();me_visual.active=1;me_visual.write=-1;
    memset(me_visual.totals,0,sizeof me_visual.totals);
    if(bytes>384u*1024u)bytes=384u*1024u;
    bytes&=~127u;
    const unsigned minimum=2u*(sizeof(MeVisualSlot)+32768u);
    if(bytes<minimum)return 0;
    /* Free heap may be split after loading the mission's banks. Try smaller
       paired slots at this resource boundary, always within the caller's
       reserve, rather than disabling all visual offload on one large miss. */
    void *memory;
    while(!(memory=memalign(64,bytes))) {
        if(bytes==minimum)return 0;
        bytes=bytes-minimum>32768u ? bytes-32768u:minimum;
    }
    memset(memory,0,bytes);me_visual.allocation=memory;me_visual.bytes=bytes;
    for(unsigned i=0;i<2;i++) {
        MeVisualSlot *s=(void *)((unsigned char *)memory+i*(bytes/2));me_visual.slot[i]=s;
        s->memory=(unsigned char *)s+sizeof *s;s->capacity=bytes/2-sizeof *s;
    }
#if defined(__PSP__) || defined(JGR_TEST_VISUAL_PIPELINE)
    /* Scratch starts clean once. Later publications touch only active
       descriptors and newly allocated payload, never another job's output. */
    sceKernelDcacheWritebackInvalidateRange(memory,bytes);
#endif
    return bytes;
}
void chars_me_pipeline_profile(unsigned out[8])
{out[0]=me_visual.bytes;memcpy(out+1,me_visual.totals,sizeof me_visual.totals);}
/* Called after the preceding GE list is fenced, before cache page allocation. */
static void visual_frame_begin(void)
{
    if(!me_visual.active)return;
    me_visual.epoch++;if(!me_visual.epoch)me_visual.epoch++;
    me_visual.write=-1;
    for(unsigned i=0;i<2;i++)if(me_visual.slot[i]) {
        MeVisualSlot *s=me_visual.slot[i];visual_poll(s);
        unsigned age=me_visual.epoch-s->epoch;
        if(age>1 && (s->ped_ticket || s->actor_ticket)){visual_cancel(s);visual_poll(s);}
        if(!s->ped_ticket && !s->actor_ticket && (!s->epoch || age>1)) {
            s->ped_ready=s->actor_ready=0;s->used=s->published=s->ped_count=s->actor_count=0;
            memset(s->pins,0,sizeof s->pins);
            if(me_visual.write<0){me_visual.write=(int)i;s->epoch=me_visual.epoch;}
        }
        for(unsigned p=0;p<GE_PACKET_PAGES;p++)if(s->pins[p])ge_packet_pinned[p]=1;
    }
    if(me_visual.write<0)me_visual.totals[6]++;
}
static MeVisualSlot *visual_write(void)
{return me_visual.write>=0 ? me_visual.slot[me_visual.write]:NULL;}
static void *visual_allocate(unsigned bytes)
{
    MeVisualSlot *s=visual_write();bytes=visual_round(bytes);
    if(!s || bytes>s->capacity-s->used)return NULL;
    void *p=s->memory+s->used;s->used+=bytes;return p;
}
static const void *visual_hold(const void *p,unsigned bytes)
{
    MeVisualSlot *s=visual_write();if(!s)return NULL;
    uintptr_t a=(uintptr_t)p,base=(uintptr_t)ge_packet_memory;
    if(a>=base && a-base<sizeof ge_packet_memory && bytes<=sizeof ge_packet_memory-(a-base)) {
        unsigned first=(unsigned)(a-base)/256u,last=((unsigned)(a-base)+bytes+255u)/256u;
        for(unsigned i=first;i<last;i++)s->pins[i]=ge_packet_pinned[i]=1;
        return p;
    }
    void *copy=visual_allocate(bytes);if(copy)memcpy(copy,p,bytes);return copy;
}
#if defined(__PSP__) || defined(JGR_TEST_VISUAL_PIPELINE)
static int visual_ped_worker(int p){return ped_render_step((void *)(uintptr_t)(unsigned)p);}
static int visual_actor_worker(int p){return actor_render_step((void *)(uintptr_t)(unsigned)p);}
#endif
static void visual_ped_kick(const PedMeJob *job,const void *const *identities)
{
    MeVisualSlot *s=visual_write();if(!s || s->ped_count)return;
    unsigned header=ped_render_job_header_bytes(job->count);
    memcpy(&s->ped,job,header);s->ped_count=job->count;
    memcpy(s->ped_identity,identities,job->count*sizeof(void *));
    /* The current camera's request list gates drawing. Never retain hidden
       output or a callback into mutable previous-frame occlusion state. */
    s->ped.have_planes=0;s->ped.occlusion=NULL;s->ped.occlusion_context=NULL;
#if defined(__PSP__) || defined(JGR_TEST_VISUAL_PIPELINE)
    sceKernelDcacheWritebackInvalidateRange(&s->ped,header);
    if(s->used>s->published)sceKernelDcacheWritebackInvalidateRange(s->memory+s->published,s->used-s->published);
    s->published=s->used;
    s->ped_ticket=me_queue_begin_visual(visual_ped_worker,(int)(uintptr_t)&s->ped);
#else
    while(!ped_render_step(&s->ped)){}s->ped_ready=1;
#endif
    if(s->ped_ticket || s->ped_ready)me_visual.totals[0]+=job->count;
}
static void visual_actor_kick(const ActorMeJob *job,const void *const *identities)
{
    MeVisualSlot *s=visual_write();if(!s || s->actor_count)return;
    s->actor=*job;s->actor_count=job->count;
    memcpy(s->actor_identity,identities,job->count*sizeof(void *));s->actor.have_planes=0;
#if defined(__PSP__) || defined(JGR_TEST_VISUAL_PIPELINE)
    sceKernelDcacheWritebackInvalidateRange(&s->actor,sizeof s->actor);
    if(s->used>s->published)sceKernelDcacheWritebackInvalidateRange(s->memory+s->published,s->used-s->published);
    s->published=s->used;
    s->actor_ticket=me_queue_begin_visual(visual_actor_worker,(int)(uintptr_t)&s->actor);
#else
    while(!actor_render_step(&s->actor)){}s->actor_ready=1;
#endif
    if(s->actor_ticket || s->actor_ready)me_visual.totals[1]+=job->count;
}
static const PedMeEntry *visual_ped_result(const void *identity,const PedMeEntry *current,unsigned index)
{
    if(!identity)return NULL;
    for(unsigned slot=0;slot<2;slot++)if(me_visual.slot[slot]) {
        MeVisualSlot *s=me_visual.slot[slot];if(me_visual.epoch-s->epoch!=1)continue;
        visual_poll(s);if(!s->ped_ready)continue;
        /* Visible pedestrians usually retain their order from the previous frame. */
        unsigned i=index;
        if(i>=s->ped_count || s->ped_identity[i]!=identity) {
            i=0;
            while(i<s->ped_count && s->ped_identity[i]!=identity)i++;
            if(i==s->ped_count)continue;
        }
        const PedMeEntry *e=s->ped.entry+i;
        if(e->bank!=current->bank || e->model!=current->model || e->motion!=current->motion ||
           e->street!=current->street || e->animation.type!=current->animation.type ||
           e->animation.route!=current->animation.route || e->animation.flags!=current->animation.flags ||
           e->animation.knock_motion!=current->animation.knock_motion ||
           (e->animation.knocked>0)!=(current->animation.knocked>0) ||
           fabsf(e->x-current->x)+fabsf(e->y-current->y)+fabsf(e->z-current->z)>32.f)return NULL;
        me_visual.totals[2]++;return e;
    }
    return NULL;
}
static const ActorMeEntry *visual_actor_result(const void *identity,const Chars *c,int model,int motion,const float *root)
{
    for(unsigned slot=0;slot<2;slot++)if(me_visual.slot[slot]) {
        MeVisualSlot *s=me_visual.slot[slot];if(me_visual.epoch-s->epoch!=1)continue;
        visual_poll(s);if(!s->actor_ready)continue;
        for(unsigned i=0;i<s->actor_count;i++)if(s->actor_identity[i]==identity) {
            const ActorMeEntry *e=s->actor.entry+i;
            if(e->bank!=c || e->model!=(unsigned)model || e->motion!=motion ||
               fabsf(e->root[3]-root[3])+fabsf(e->root[7]-root[7])+fabsf(e->root[11]-root[11])>32.f)return NULL;
            me_visual.totals[3]++;return e;
        }
    }
    return NULL;
}
