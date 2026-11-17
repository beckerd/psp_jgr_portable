#include "prop_render_job.h"
#if defined(__PSP__) || defined(JGR_TEST_PROP_ME)
#include "me.h"
#include "me_queue.h"
#endif
typedef struct {
    /* CPU bookkeeping has no cache line in common with worker output. */
    const Chars *owner;const void *instance;
    unsigned revision,ticket,ready,clean;
    PropMeJob job __attribute__((aligned(64)));
} __attribute__((aligned(64))) PropMeSlot;
static PropMeSlot *prop_me_slots;
static const Chars *prop_me_bank;
static unsigned prop_me_work[6];
typedef char PropMeBudget[(2*sizeof(PropMeSlot)+sizeof prop_me_work+64<=CHAR_PROP_ME_BYTES)?1:-1];
void chars_material_me_totals(unsigned out[6]){memcpy(out,prop_me_work,sizeof prop_me_work);}
int chars_material_prefetch_open(const Chars *c)
{
#if defined(__PSP__) || defined(JGR_TEST_PROP_ME)
    if(prop_me_slots)return prop_me_bank==c;
    if(!c || !c->h || !me_available())return 0;
    prop_me_slots=memalign(64,2*sizeof *prop_me_slots);
    if(!prop_me_slots){prop_me_work[4]++;return 0;}
    memset(prop_me_slots,0,2*sizeof *prop_me_slots);prop_me_bank=c;
    /* The callback takes a slot index and reads this stable pointer on ME. */
    sceKernelDcacheWritebackRange(&prop_me_slots,sizeof prop_me_slots);
    return 1;
#else
    (void)c;return 0;
#endif
}
#if defined(__PSP__) || defined(JGR_TEST_PROP_ME)
static int prop_me_chunk(int slot){return prop_render_step(&prop_me_slots[slot].job);}
#endif
static void prop_me_poll(PropMeSlot *s)
{
    if(!s->ticket)return;
#if defined(__PSP__) || defined(JGR_TEST_PROP_ME)
    unsigned a,b,c;int result=me_queue_poll(s->ticket,&a,&b,&c);
    if(result<0)return;
    s->ticket=0;s->ready=result==1;
    if(result) {
        /* CPU imports a completed immutable vertex block into the existing
           pinned GE cache. Matrices and local-light scratch stay ME-owned. */
        sceKernelDcacheInvalidateRange(s->job.output,s->job.vertices*sizeof *s->job.output);
    } else prop_me_work[5]++;
#else
    (void)s;
#endif
}
static int prop_me_matches(const PropMeSlot *s,const Chars *c,int ci,const float *root,int motion,float frame)
{
    return s->owner==c && s->instance==material_cache_instance && s->revision==material_cache_revision &&
        s->job.model==(unsigned)ci && s->job.motion==motion && s->job.frame==frame &&
        !memcmp(s->job.root,root,64) && !memcmp(&s->job.light,scene_light[0],sizeof(CharLight));
}
void chars_material_prefetch_retire(const Chars *c,const void *instance)
{
    if(!prop_me_slots || !instance)return;
    for(unsigned i=0;i<2;i++) {
        PropMeSlot *s=prop_me_slots+i;if(s->owner!=c || s->instance!=instance)continue;
        /* Invalidate identity immediately, but retain bank ownership and
           the ticket until completion. A running ME chunk still owns its
           output buffer; cancellation never waits or recycles that memory. */
        s->instance=NULL;s->ready=0;
#if defined(__PSP__) || defined(JGR_TEST_PROP_ME)
        if(s->ticket)me_queue_cancel(s->ticket);
#endif
    }
}
int chars_material_prefetch(Chars *c,int ci,const float root[16],int motion,float frame,int submit)
{
    if(!material_cache_enabled || !material_resident_enabled || !material_cache_instance || !scene_light[0] ||
       !c || !c->h || (unsigned)ci>=c->h->n_chars || !root || !isfinite(frame) || motion < -1)return 0;
    const JgcChar *ch=c->chars+ci;
    if(!ch->nbones || ch->nbones>PROP_ME_BONES || c->motion_owner)return 0;
    unsigned batches[PROP_ME_BATCHES],offsets[PROP_ME_BATCHES],count=0,vertices=0;int complete=1;
    for(unsigned bi=0;bi<ch->nbones;bi++) {
        const JgcBone *bone=c->bones+ch->bone0+bi;
        if(bone->parent-(int)ch->bone0>=(int)bi)return 0;
        for(unsigned j=bone->batch0;j<bone->batch0+bone->nbatch;j++) {
            const JgcBatch *b=c->batch+j;
            if(count==PROP_ME_BATCHES || !material_cache_supported(c,b) || b->n_vert>PROP_ME_VERTICES-vertices)return 0;
            batches[count]=j;offsets[count++]=vertices;vertices+=b->n_vert;
            if(!material_cache_peek(c,b))complete=0;
        }
    }
    if(!count)return 0;
    /* Even completed jobs remain owned until polled, including after CPU
       fallback warmed the cache. Retire them before taking this shortcut. */
    if(prop_me_slots)for(unsigned i=0;i<2;i++)prop_me_poll(prop_me_slots+i);
    if(complete)return 1;
    if(!prop_me_slots || prop_me_bank!=c)return 0;
    for(unsigned i=0;i<2;i++) {
        PropMeSlot *s=prop_me_slots+i;
        if(!prop_me_matches(s,c,ci,root,motion,frame))continue;
        if(s->ticket){if(!submit)prop_me_work[2]++;return 0;}
        if(!s->ready)continue;
        int all=1;unsigned copied=0;
        for(unsigned k=0;k<count;k++) {
            const JgcBatch *b=c->batch+batches[k];if(material_cache_peek(c,b))continue;
            MaterialCacheEntry *slot=material_cache_lookup(c,b);
            if(!slot || !material_cache_store(slot,c,b,(const DrawVert *)(s->job.output+offsets[k])))all=0;
            else copied++;
        }
        if(copied)prop_me_work[1]++;
        for(unsigned k=0;k<count;k++)if(!material_cache_peek(c,c->batch+batches[k]))all=0;
        if(all){s->ready=0;s->owner=NULL;}
        return all;
    }
    if(!submit)return 0;
#if defined(__PSP__) || defined(JGR_TEST_PROP_ME)
    if(!me_available()){prop_me_work[4]++;return 0;}
    for(unsigned i=0;i<2;i++) {
        PropMeSlot *s=prop_me_slots+i;if(s->ticket)continue;
        s->owner=c;s->instance=material_cache_instance;s->revision=material_cache_revision;s->ready=0;
        PropMeJob *j=&s->job;j->bank=*c;j->light=*scene_light[0];memcpy(j->root,root,64);
        j->model=ci;j->motion=motion;j->frame=frame;j->count=count;j->vertices=vertices;j->phase=0;
        j->bone_mask[0]=j->bone_mask[1]=0;j->geometry_only=0;
        memcpy(j->batches,batches,count*sizeof *batches);memcpy(j->offsets,offsets,count*sizeof *offsets);
        sceKernelDcacheWritebackInvalidateRange(j,s->clean ? offsetof(PropMeJob,mats):sizeof *j);s->clean=1;
        /* chars_load publishes source geometry/motions; the optional load
           merge publishes its rewritten directory. Only this job is dirty. */
        s->ticket=me_queue_begin_visual_published(prop_me_chunk,(int)i);
        if(s->ticket){prop_me_work[0]++;return 0;}
        s->owner=NULL;prop_me_work[4]++;return 0;
    }
    prop_me_work[3]++;
#endif
    return 0;
}
static void forget_prop_me(const Chars *c)
{
    if(!prop_me_slots || prop_me_bank!=c)return;
    for(unsigned i=0;i<2;i++) {
        PropMeSlot *s=prop_me_slots+i;if(s->owner!=c)continue;
#if defined(__PSP__) || defined(JGR_TEST_PROP_ME)
        /* Asset lifetime fence only. Rendering has no wait/cancel loop. */
        if(s->ticket) {
            unsigned a,b,c;int result;
            me_queue_cancel(s->ticket);
            /* Use the transport's reset/timeout fence during teardown too;
               a stopped worker must not leave an unbounded poll loop. */
            while((result=me_queue_wait(s->ticket,&a,&b,&c))<0)sceKernelDelayThread(1000);
            if(!result)prop_me_work[5]++;
            s->ticket=0;
        }
#endif
        s->owner=NULL;s->ready=0;
    }
    free(prop_me_slots);prop_me_slots=NULL;prop_me_bank=NULL;
}
