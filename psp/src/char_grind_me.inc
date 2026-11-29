#include "grind_render.h"
#include "grind_render_job.h"
#include "grind_light_job.h"
#include "stage_placed_draw.h"
#ifndef JGR_TEST_GRIND_ME
#define JGR_TEST_GRIND_ME 0
#endif
#if GRIND_RENDER_PROFILING
#define GRIND_RECORD(...) do{__VA_ARGS__;}while(0)
static unsigned grind_render_stats[GRIND_RENDER_COUNTERS];
void chars_grind_me_profile(unsigned out[GRIND_RENDER_COUNTERS])
{memcpy(out,grind_render_stats,sizeof grind_render_stats);}

void chars_grind_me_cpu_draw(unsigned family)
{
    if(family<3)grind_render_stats[family==0 ? GRIND_RENDER_CPU_SIGNS:
                                  family==1 ? GRIND_RENDER_CPU_LIFTS:GRIND_RENDER_CPU_LIGHTS]++;
}
#else
#define GRIND_RECORD(...) ((void)0)
#endif

#if defined(__PSP__) || JGR_TEST_GRIND_ME
/* Each family has an immutable display bank and an independently owned work
   bank. A pending ticket survives successive gameplay frames. Only an actual
   frame fence releases GE references; only transport retirement releases ME
   ownership. Entry directories never live on a cache line owned by the ME. */
enum {GRIND_SIGNS_JOB,GRIND_LIGHTS_JOB,GRIND_LIFTS_JOB,GRIND_VISUAL_JOBS};
typedef struct {
    void *data;
    unsigned ticket,epoch,ready,pinned,declined;
    unsigned char index[GRIND_RENDER_ENTRIES];
} GrindPacketSlot;
typedef struct {
    GrindPacketSlot slots[2];
    int front,write;
} GrindPacketPair;
static struct {
    void *allocation;unsigned bytes,epoch,offer_targets;
    unsigned previous_targets,every_frame,phase;
    GrindPacketPair family[GRIND_VISUAL_JOBS];
    const Chars *banks[2];const Stage *stage;
    signed char chosen[GRIND_RENDER_ENTRIES];
    unsigned last_ready[GRIND_RENDER_ENTRIES];
#if GRIND_RENDER_PROFILING
    struct {unsigned view,source,model;} presented_lift[2];
#if JGR_GRIND_PIECE_REUSE
    unsigned reuse_hits,reuse_vertices;
#endif
#endif
} grind_transport;
static unsigned grind_aligned(unsigned bytes){return (bytes+63u)&~63u;}
static void grind_me_frame_fenced(void)
{
    if(grind_transport.allocation)for(unsigned f=0;f<GRIND_VISUAL_JOBS;f++)for(unsigned i=0;i<2;i++)grind_transport.family[f].slots[i].pinned=0;
}
static void grind_job_publish(void *ptr,unsigned bytes)
{
#if defined(__PSP__) || JGR_TEST_GRIND_ME==2
    sceKernelDcacheWritebackInvalidateRange(ptr,bytes);
#else
    (void)ptr;(void)bytes;
#endif
}
static void grind_job_import(void *ptr,unsigned bytes)
{
#if defined(__PSP__) || JGR_TEST_GRIND_ME==2
    if(bytes)sceKernelDcacheInvalidateRange(ptr,bytes);
#else
    (void)ptr;(void)bytes;
#endif
}


/* Both elevator LODs have 6 bones and 13 material batches each. Reserve
   space for two cabins and near-plane cuts before sizing the sign arena. */
enum {GRIND_LIFT_BONES=6,GRIND_LIFT_BATCHES=26,GRIND_LIFT_VERTICES=1280};
static void grind_geometry_bank(unsigned family,unsigned slot,unsigned char *base,
                                unsigned matrices,unsigned draws,unsigned bytes)
{
    GrindRenderJob *j=(void *)base;
    grind_transport.family[family].slots[slot].data=j;
#if defined(__PSP__) && CHAR_GE_SKINNING
    j->ge_precision=1;
#endif
    unsigned offset=grind_aligned(sizeof *j);
    j->matrices=(void *)(base+offset);j->matrix_capacity=matrices;
    offset+=matrices*sizeof *j->matrices;
    j->draws=(void *)(base+offset);j->draw_capacity=draws;
    offset+=grind_aligned(draws*sizeof *j->draws);
    j->vertices=(void *)(base+offset);j->vertex_capacity=(bytes-offset)/sizeof *j->vertices;
}
int chars_grind_me_open(unsigned budget)
{
    if(grind_transport.allocation)return grind_transport.bytes;
#if JGR_TEST_GRIND_ME != 1
    if(!me_available())return 0;
#endif
    unsigned head=grind_aligned(sizeof(GrindRenderJob)),light=grind_aligned(sizeof(GrindLightJob));
    unsigned cache=JGR_GRIND_PIECE_REUSE ? (unsigned)GRIND_PIECE_CACHE_BYTES:0;
    unsigned lift_header=head+GRIND_LIFT_BONES*64u+grind_aligned(GRIND_LIFT_BATCHES*sizeof(GrindRenderBatch));
    unsigned fixed=light+lift_header+head+GRIND_RENDER_BONES*64u;
    /* At least one cabin and some sign geometry fit in a constrained arena.
       Unused lift capacity goes to signs for larger budgets. */
    unsigned minimum=2*(fixed+24u*1024u)+cache;
    unsigned bytes=(budget>640u*1024u ? 640u*1024u:budget)&~127u;
    unsigned char *base=NULL;
    while(bytes>=minimum && !(base=memalign(64,bytes)))bytes=(bytes*3u/4u)&~127u;
    if(!base)return 0;
    memset(base,0,bytes);memset(&grind_transport,0,sizeof grind_transport);
    grind_transport.allocation=base;grind_transport.bytes=bytes;
    unsigned stride=((bytes-cache)/2u)&~63u;
    unsigned lift_vertices=grind_aligned(GRIND_LIFT_VERTICES*sizeof(PropMeVertex));
    unsigned available=(stride-fixed)/2u & ~63u;
    if(lift_vertices>available)lift_vertices=available;
    unsigned lift=lift_header+lift_vertices;
    for(unsigned i=0;i<2;i++) {
        unsigned char *page=base+i*stride;
        grind_transport.family[GRIND_LIGHTS_JOB].slots[i].data=page;
        grind_geometry_bank(GRIND_LIFTS_JOB,i,page+light,GRIND_LIFT_BONES,GRIND_LIFT_BATCHES,lift);
        unsigned sign_bytes=stride-light-lift;
        unsigned sign_draws=((sign_bytes-head-GRIND_RENDER_BONES*64u)/8u)/sizeof(GrindRenderBatch);
        grind_geometry_bank(GRIND_SIGNS_JOB,i,page+light+lift,GRIND_RENDER_BONES,sign_draws,sign_bytes);
        GrindRenderJob *signs=grind_transport.family[GRIND_SIGNS_JOB].slots[i].data;
        if(cache)signs->cache=(void *)(base+bytes-cache);
    }
    for(unsigned f=0;f<GRIND_VISUAL_JOBS;f++)grind_transport.family[f].front=grind_transport.family[f].write=-1;
    grind_job_publish(base,bytes);
    GRIND_RECORD(memset(grind_render_stats,0,sizeof grind_render_stats);
                 grind_render_stats[GRIND_RENDER_MEMORY]=bytes);
    return bytes;
}
static void grind_geometry_ready(GrindPacketSlot *slot)
{
    GrindRenderJob *j=slot->data;slot->declined=0;
    for(unsigned i=0;i<j->count;i++){
        const GrindRenderEntry *entry=j->entries+i;
        if(!entry->ready){slot->declined++;continue;}
        if(slot->index[entry->placement]!=0xff)grind_transport.last_ready[entry->placement]=slot->epoch;
    }
    GRIND_RECORD(grind_render_stats[GRIND_RENDER_DECLINED]+=slot->declined);
#if GRIND_RENDER_PROFILING && JGR_GRIND_PIECE_REUSE
    if(j->cache) {
        size_t start=offsetof(GrindPieceCache,hits)&~(size_t)63;
#if JGR_TEST_GRIND_ME != 1
        grind_job_import((unsigned char *)j->cache+start,grind_aligned(offsetof(GrindPieceCache,data)-start));
#else
        (void)start;
#endif
        grind_render_stats[GRIND_RENDER_REUSE_HITS]+=j->cache->hits-grind_transport.reuse_hits;
        grind_render_stats[GRIND_RENDER_REUSE_VERTICES]+=j->cache->reused_vertices-grind_transport.reuse_vertices;
        grind_transport.reuse_hits=j->cache->hits;grind_transport.reuse_vertices=j->cache->reused_vertices;
    }
#endif
}
static void grind_completed(unsigned f,int i)
{
    GrindPacketPair *p=grind_transport.family+f;
    p->slots[i].ready=1;p->front=i;
    if(f!=GRIND_LIGHTS_JOB)grind_geometry_ready(p->slots+i);
    GRIND_RECORD(grind_render_stats[GRIND_RENDER_READY]++);
}
#if JGR_TEST_GRIND_ME != 1
static int grind_geometry_chunk(int arg)
{
#ifdef __PSP__
    return grind_render_step((void *)(uintptr_t)(unsigned)arg);
#else
    return grind_render_step(grind_transport.family[(unsigned)arg/2].slots[(unsigned)arg%2].data);
#endif
}
static int grind_light_chunk(int arg)
{
#ifdef __PSP__
    return grind_light_step((void *)(uintptr_t)(unsigned)arg);
#else
    return grind_light_step(grind_transport.family[GRIND_LIGHTS_JOB].slots[arg].data);
#endif
}
static int grind_ticket_status(unsigned ticket,int teardown,unsigned *chunks,unsigned *ticks,unsigned *maximum)
{
    int result=me_queue_poll(ticket,chunks,ticks,maximum);
    if(teardown && result<0){
        /* The enclosing level retirement already canceled these tickets
           before its actor/GE fences. Wait only if the worker still holds
           assets about to be deallocated. */
        while((result=me_queue_wait(ticket,chunks,ticks,maximum))<0)sceKernelDelayThread(1000);
    }
    return result;
}
static void grind_retire(unsigned family,int teardown)
{
    GrindPacketPair *pair=grind_transport.family+family;
    for(unsigned i=0;i<2;i++) {
        GrindPacketSlot *slot=pair->slots+i;
        if(!slot->ticket)continue;
#if GRIND_RENDER_PROFILING
        unsigned chunks,ticks,max;
        int result=grind_ticket_status(slot->ticket,teardown,&chunks,&ticks,&max);
#else
        int result=grind_ticket_status(slot->ticket,teardown,NULL,NULL,NULL);
#endif
        if(result<0)continue;
        slot->ticket=0;
        GRIND_RECORD(grind_render_stats[GRIND_RENDER_CHUNKS]+=chunks;grind_render_stats[GRIND_RENDER_TICKS]+=ticks;
                     if(max>grind_render_stats[GRIND_RENDER_MAX_TICKS])grind_render_stats[GRIND_RENDER_MAX_TICKS]=max);
        if(family!=GRIND_LIGHTS_JOB){
            GrindRenderJob *j=slot->data;grind_job_import(j,grind_aligned(sizeof *j));
            if(result==1)grind_job_import(j->draws,grind_aligned(j->draw_count*sizeof *j->draws));
#if JGR_GRIND_PIECE_REUSE
            else if(j->cache){
                GRIND_RECORD(grind_transport.reuse_hits=grind_transport.reuse_vertices=0);
                memset(j->cache,0,GRIND_PIECE_CACHE_BYTES);grind_job_publish(j->cache,GRIND_PIECE_CACHE_BYTES);
            }
#endif
        }else {
            GrindLightJob *j=slot->data;
            grind_job_import(j,grind_aligned(offsetof(GrindLightJob,vertices)));
            grind_job_import((unsigned char *)j+(offsetof(GrindLightJob,phase)&~(size_t)63),
                             grind_aligned(sizeof *j)-(offsetof(GrindLightJob,phase)&~(size_t)63));
        }
        if(result==1 && !teardown)grind_completed(family,(int)i);
        else {slot->ready=0;GRIND_RECORD(if(!teardown)grind_render_stats[GRIND_RENDER_FAILED]++);}
    }
}
#else
static void grind_retire(unsigned f,int teardown){(void)f;(void)teardown;}
#endif
static GrindPacketSlot *grind_writer(unsigned f)
{
    GrindPacketPair *p=grind_transport.family+f;p->write=-1;
    grind_retire(f,0);
    int i=p->front==0 ? 1:0;
    if(p->slots[0].ticket || p->slots[1].ticket || p->slots[i].pinned)return NULL;
    p->write=i;p->slots[i].ready=0;p->slots[i].epoch=grind_transport.epoch;
    return p->slots+i;
}
static unsigned grind_refresh_targets(unsigned targets,unsigned every_frame)
{
    if(targets!=grind_transport.previous_targets || every_frame!=grind_transport.every_frame){
        grind_transport.previous_targets=targets;
        grind_transport.every_frame=every_frame;
        grind_transport.phase=0;
    }
    if(!targets || every_frame)return targets;
    /* One repeating twelve-view cycle. Both slower families get an
       immediate first offer; lifts are eligible on every rendered view. */
    unsigned phase=grind_transport.phase;
    grind_transport.phase=(phase+1)%12;
    if(phase%3)targets&=~GRIND_SIGNS_ON_ME;
    if(phase%4)targets&=~GRIND_LIGHTS_ON_ME;
    return targets;
}
static int grind_begin_geometry(unsigned family,const float view[16],const float planes[6][4],
                                const float guard[6][4],const CharLight *normal,
                                const CharLight *cel,const float clip[16])
{
    GrindPacketSlot *s=grind_writer(family);
    if(!s)return 0;
    memset(s->index,0xff,sizeof s->index);
    GrindRenderJob *j=s->data;
    j->count=j->draw_count=j->matrix_count=j->vertex_count=j->next=j->phase=0;
    j->has_planes=planes!=NULL;j->has_guard=guard!=NULL;
    if(planes)memcpy(j->planes,planes,sizeof j->planes);
    if(guard)memcpy(j->guard,guard,sizeof j->guard);
    j->widen_sides=family==GRIND_SIGNS_JOB && !grind_transport.every_frame && planes && clip;
    if(j->widen_sides)memcpy(j->retained_clip,clip,sizeof j->retained_clip);
    memcpy(j->view,view,sizeof j->view);j->normal=*normal;j->cel=*cel;
    return 1;
}
unsigned chars_grind_me_begin(const float view[16],const float planes[6][4],const float guard[6][4],
                              const CharLight *normal,const CharLight *cel,unsigned targets,unsigned every_frame,
                              const float clip[16])
{
    if(!++grind_transport.epoch)++grind_transport.epoch;
    memset(grind_transport.chosen,-2,sizeof grind_transport.chosen);
    for(unsigned f=0;f<GRIND_VISUAL_JOBS;f++)grind_transport.family[f].write=-1;
    if(!grind_transport.allocation || !view || !normal || !cel)targets=0;
#if JGR_TEST_GRIND_ME != 1
    if(targets && !me_available())targets=0;
#endif
    targets=grind_refresh_targets(targets,every_frame);
    if((targets&GRIND_LIFTS_ON_ME) && !grind_begin_geometry(GRIND_LIFTS_JOB,view,planes,guard,normal,cel,clip))
        targets&=~GRIND_LIFTS_ON_ME;
    if((targets&GRIND_SIGNS_ON_ME) && !grind_begin_geometry(GRIND_SIGNS_JOB,view,planes,guard,normal,cel,clip))
        targets&=~GRIND_SIGNS_ON_ME;
    grind_transport.offer_targets=targets;
    return targets;
}
static unsigned grind_cached_passes(const Chars *c,unsigned model,const void *instance,const CharLight *light)
{
    if(!instance || !material_fast_enabled || !material_resident_enabled)return 0;
    const void *prior=material_cache_instance;unsigned revision=material_cache_revision;
    const CharLight *old=scene_light[0];scene_light[0]=light;
    chars_material_cache_scope(instance,1);
    const JgcChar *ch=c->chars+model;
    unsigned result=(unsigned)material_cached_pass(c,ch,NULL,0) | (unsigned)material_cached_pass(c,ch,NULL,1)<<1;
    chars_material_cache_scope(prior,revision);scene_light[0]=old;return result;
}
void chars_grind_me_add(unsigned placement,const Chars *bank,unsigned model,const float root[16],
                        int motion,unsigned frame,const CharPose *pose,unsigned hidden_meshes,
                        const CharMaterialBounds *bounds,int use_guard,const void *cached_instance)
{
    unsigned family=placement<31 ? GRIND_SIGNS_JOB:GRIND_LIFTS_JOB;
    GrindPacketPair *pair=grind_transport.family+family;
    if(pair->write<0)return;
    GrindPacketSlot *slot=pair->slots+pair->write;GrindRenderJob *j=slot->data;
    if(!bank || !bank->h || !root ||
       placement>=GRIND_RENDER_ENTRIES || model>=bank->h->n_chars || j->count==GRIND_RENDER_ENTRIES ||
       slot->index[placement]!=0xff || bank->vert_stride!=40 || bank->lighting || bank->motion_owner)return;
    const JgcChar *ch=bank->chars+model;
    if(!ch->nbones || ch->nbones>GRIND_RENDER_BONES || (pose && (ch->nbones!=6 || placement<31)))return;
    unsigned bank_slot=placement<31 ? 0:1;
    if(grind_transport.banks[bank_slot] && grind_transport.banks[bank_slot]!=bank)return;
    if(!grind_transport.banks[bank_slot]) {
        /* Models, merged geometry and animation keys are published by the
           loaders. Bounds and the final pointer directory are built later. */
#ifdef __PSP__
        sceKernelDcacheWritebackRange((void *)bank,sizeof *bank);
        /* Sign repairs may reorder batches and page pointers after the
           paged loader publishes its original directory. */
        sceKernelDcacheWritebackRange(bank->bones,bank->h->n_bones*sizeof *bank->bones);
        if(bank->geometry)sceKernelDcacheWritebackRange(bank->geometry,bank->h->n_batches*sizeof *bank->geometry);
        if(bounds)sceKernelDcacheWritebackRange((void *)bounds,bank->h->n_bones*sizeof *bounds);
        if(bank->batch_owner_offsets)sceKernelDcacheWritebackRange(bank->batch_owner_offsets,bank->batch_owner_bytes);
        if(bank->render_radius)sceKernelDcacheWritebackRange(bank->render_radius,bank->h->n_bones*sizeof(float));
        if(bank->motion_radius)sceKernelDcacheWritebackRange(bank->motion_radius,bank->h->n_chars*sizeof(float));
#endif
        grind_transport.banks[bank_slot]=bank;
    }
    unsigned i=j->count++;slot->index[placement]=i;
    GrindRenderEntry *e=j->entries+i;
    e->placement=placement;e->bank=bank;e->bounds=bounds;e->model=model;e->motion=motion;e->frame=(float)frame;
    memcpy(e->root,root,sizeof e->root);e->hidden_meshes=hidden_meshes;e->has_pose=pose!=NULL;
    e->pose=pose ? j->lift_poses[placement-31]:NULL;
    if(pose)memcpy(j->lift_poses[placement-31],pose,sizeof j->lift_poses[0]);
    e->use_guard=use_guard;e->ready=0;
    e->cached_passes=grind_cached_passes(bank,model,cached_instance,&j->normal);
}
/* An older display packet that completes after a sector exit must not
   resurrect a retired sign when that placement later respawns. */
void chars_grind_me_forget_placement(unsigned placement)
{
    if(placement>=GRIND_RENDER_ENTRIES)return;
    unsigned family=placement<31 ? GRIND_SIGNS_JOB:GRIND_LIFTS_JOB;
    for(unsigned i=0;i<2;i++)grind_transport.family[family].slots[i].index[placement]=0xff;
    grind_transport.chosen[placement]=-1;grind_transport.last_ready[placement]=0;
    GRIND_RECORD(if(placement>=31)grind_transport.presented_lift[placement-31].view=0);
}
static int grind_slot_has(const GrindPacketSlot *slot,unsigned placement,const Chars *bank,unsigned model)
{
    if(!slot->ready || slot->ticket || slot->index[placement]==0xff)return 0;
    const GrindRenderJob *j=slot->data;
    const GrindRenderEntry *e=j->entries+slot->index[placement];
    return e->ready && e->bank==bank && e->model==(int)model;
}
static void grind_submit(unsigned family)
{
    GrindPacketPair *pair=grind_transport.family+family;int i=pair->write;
    if(i<0)return;
    pair->write=-1;GrindPacketSlot *s=pair->slots+i;
#if JGR_TEST_GRIND_ME==1
    int done;
    do{
        grind_render_stats[GRIND_RENDER_CHUNKS]++;
        done=family==GRIND_LIGHTS_JOB ? grind_light_step(s->data):grind_render_step(s->data);
    }while(!done);
#ifdef __PSP__
    if(family!=GRIND_LIGHTS_JOB){
        GrindRenderJob *j=s->data;
        if(j->vertex_count)sceKernelDcacheWritebackRange(j->vertices,j->vertex_count*sizeof *j->vertices);
    }else{
        GrindLightJob *j=s->data;
        if(j->vertex_count)sceKernelDcacheWritebackRange(j->vertices,j->vertex_count*sizeof *j->vertices);
    }
#endif
    grind_completed(family,i);
#else
    int arg=family==GRIND_LIGHTS_JOB ? i:(int)(family*2)+i;
#ifdef __PSP__
    arg=(int)(uintptr_t)s->data;
#endif
    s->ticket=me_queue_begin_visual_published(family==GRIND_LIGHTS_JOB ? grind_light_chunk:grind_geometry_chunk,arg);
    if(!s->ticket){GRIND_RECORD(grind_render_stats[GRIND_RENDER_FAILED]++);return;}
#endif
    GRIND_RECORD(grind_render_stats[GRIND_RENDER_QUEUED]++;
                 grind_render_stats[family==GRIND_LIFTS_JOB ? GRIND_RENDER_QUEUED_LIFTS:
                                    family==GRIND_LIGHTS_JOB ? GRIND_RENDER_QUEUED_LIGHTS:GRIND_RENDER_QUEUED_SIGNS]++);
}
void chars_grind_me_kick(unsigned target)
{
    unsigned family=target==GRIND_LIFTS_ON_ME ? GRIND_LIFTS_JOB:GRIND_SIGNS_JOB;
    GrindPacketPair *p=grind_transport.family+family;
    if(p->write<0)return;
    GrindPacketSlot *s=p->slots+p->write;GrindRenderJob *j=s->data;
    if(!j->count){p->write=-1;return;}
    /* Only an overflowing bank changes preparation order. Newly visible
       placements go first, then those waiting longest for a successful
       packet. Sorting small indices leaves the GE draw order untouched. */
    if(p->front>=0 && p->slots[p->front].declined){
        unsigned count=j->count;
        unsigned char order[GRIND_RENDER_ENTRIES],moved[GRIND_RENDER_ENTRIES]={0};
        unsigned ages[GRIND_RENDER_ENTRIES];
        for(unsigned n=0;n<count;n++){
            unsigned last=grind_transport.last_ready[j->entries[n].placement];
            ages[n]=last ? grind_transport.epoch-last:~0u;
            unsigned at=n;
            while(at && ages[order[at-1]]<ages[n]){
                order[at]=order[at-1];at--;
            }
            order[at]=n;
        }
        for(unsigned k=0;k<count;k++)if(!moved[k]){
            unsigned t=k;GrindRenderEntry tmp=j->entries[k];
            while(order[t]!=k){moved[t]=1;j->entries[t]=j->entries[order[t]];t=order[t];}
            moved[t]=1;j->entries[t]=tmp;
        }
        for(unsigned k=0;k<count;k++)s->index[j->entries[k].placement]=k;
    }
#if JGR_TEST_GRIND_ME != 1
    grind_job_publish(j,grind_aligned(offsetof(GrindRenderJob,entries)+j->count*sizeof *j->entries));
    size_t tail=offsetof(GrindRenderJob,lift_poses)&~(size_t)63;
    grind_job_publish((unsigned char *)j+tail,grind_aligned(offsetof(GrindRenderJob,bone)-tail));
#endif
    grind_submit(family);
}
/* Both cabin LODs use motion 0 of the near hierarchy. Its root translates
   along local Y. A delayed worker can retain the articulated mesh, while
   the model translation follows the same integer key as the ride floor. */
typedef struct {
    const JgcChan *channels;
    const unsigned char *keys;
    unsigned from,to;
    float cabin[16],source_y,current_y;
} GrindLiftOffset;
static void grind_lift_model_offset(const GrindRenderEntry *e,unsigned frame,GrindLiftOffset *offset)
{
    const Chars *c=e->bank;
    offset->channels=(const JgcChan *)chars_data(c,c->motions[0].chan0);
    offset->keys=chars_data(c,c->h->off_keys);
    offset->from=(unsigned)e->frame;offset->to=frame;
    m_ident(offset->cabin);
    unsigned count=offset->channels[0].npos;
    if(!count){offset->source_y=offset->current_y=e->root[7];return;}
    const float (*p)[3]=(const float (*)[3])(offset->keys+offset->channels[0].off_pos);
    float old=p[offset->from<count ? offset->from:count-1][1];
    float next=p[frame<count ? frame:count-1][1];
    float dy=next-old;
    offset->source_y=e->root[7]+e->root[5]*old;
    offset->current_y=e->root[7]+e->root[5]*next;
    for(unsigned axis=0;axis<3;axis++)offset->cabin[4*axis+3]=e->root[4*axis+1]*dy;
}
static void grind_lift_cable_model(const GrindRenderEntry *e,const GrindLiftOffset *offset,
                                   const JgcBone *bones,unsigned bone,float model[16])
{
    /* Both placements rotate only around Y. Each cable has its own fixed
       pivot on the cabin and scales vertically to the roof. The same affine
       correction applies to the ME's clipped triangles and GE-skinned data. */
    memcpy(model,offset->cabin,sizeof offset->cabin);
    const JgcChan *ch=offset->channels+bone;
    if(!ch->nscl)return;
    const float (*scale)[3]=(const float (*)[3])(offset->keys+ch->off_scl);
    unsigned last=ch->nscl-1;
    float old=scale[offset->from<last ? offset->from:last][1];
    float next=scale[offset->to<last ? offset->to:last][1];
    if(old==0.f || old==next)return;
    float ratio=next/old;
    float height=e->root[5]*bones[bone].pos[1];
    model[5]=ratio;model[7]=(offset->current_y+height)-ratio*(offset->source_y+height);
}
int chars_grind_me_draw(unsigned placement,Chars *c,unsigned model,unsigned pass,unsigned lift_frame)
{
    if(placement>=GRIND_RENDER_ENTRIES || pass>1)return 1;
    unsigned family=placement<31 ? GRIND_SIGNS_JOB:GRIND_LIFTS_JOB;
    GrindPacketPair *pair=grind_transport.family+family;
    int selected=grind_transport.chosen[placement];
    if(!grind_transport.allocation)selected=-1;
    else if(selected==-2){
        grind_retire(family,0);selected=-1;
        if(pair->front>=0)for(unsigned k=0;k<2;k++){
            int i=pair->front^(int)k;
            if(grind_slot_has(pair->slots+i,placement,c,model)){selected=i;break;}
        }
        grind_transport.chosen[placement]=selected;
    }
    if(selected<0){
        GRIND_RECORD(grind_render_stats[GRIND_RENDER_LATE_PASSES]++;
                     grind_render_stats[placement<31 ? GRIND_RENDER_COLD_SIGNS:GRIND_RENDER_COLD_LIFTS]++);
        return 1;
    }
    GrindPacketSlot *s=pair->slots+selected;const GrindRenderJob *j=s->data;
    const GrindRenderEntry *e=j->entries+s->index[placement];
#if GRIND_RENDER_PROFILING
    unsigned before=c->drawn_tris;
#endif
    MaterialPassState state;int begun=0;
    int retime=family==GRIND_LIFTS_JOB && lift_frame!=(unsigned)e->frame;
    GrindLiftOffset offset;
    const JgcBone *bones=c->bones+c->chars[model].bone0;
    unsigned previous_piece=0;
    for(unsigned at=e->first_draw;at<e->first_draw+e->num_draws;at++) {
        const GrindRenderBatch *d=j->draws+at;const JgcBatch *b=c->batch+d->batch;
        if((b->flags&1)!=pass)continue;
        if(!begun){
            if(retime)grind_lift_model_offset(e,lift_frame,&offset);
            material_pass_begin(&state,retime ? offset.cabin:NULL);
            begun=1;
        }
        if(!material_batch_state(&state,c,b,NULL,pass,d->clipped) || !d->count)continue;
        if(retime){
            unsigned piece=d->batch==bones[1].batch0 ? 1:d->batch==bones[2].batch0 ? 2:0;
            if(piece!=previous_piece){
                if(piece){
                    float cable[16];grind_lift_cable_model(e,&offset,bones,piece,cable);gu_model(cable);
                }else gu_model(offset.cabin);
                previous_piece=piece;
            }
        }
        unsigned format=d->indices ? VFMT:VFMT&~GU_INDEX_16BIT;
        const void *vertices=j->vertices+d->first_vertex;
        if(j->ge_precision && d->ge_skin) {
            /* These few matrices are the CPU's only reads from the vertex
               arena. An uncached view sees the worker's published values;
               no vertex buffer import, transform, palette build or copy. */
            const float *palette=vertices;
#if defined(__PSP__) && JGR_TEST_GRIND_ME != 1
            palette=(const float *)((uintptr_t)palette|0x40000000u);
#endif
            for(unsigned k=0;k<d->ge_skin;k++)ge_submit_bone(k,palette+16*k);
            vertices=(const float *)vertices+16*d->ge_skin;
            format|=GU_WEIGHT_8BIT|GU_WEIGHTS(d->ge_skin);
        }
        ge_submit_draw(GU_TRIANGLES,format,d->count,d->indices,vertices);
        s->pinned=1;c->drawn_tris+=d->count/3;
    }
    if(begun)material_pass_end(&state);
    GRIND_RECORD(if(placement>=31 && !pass && (unsigned)c->drawn_tris!=before){
        unsigned lift=placement-31;
        if(grind_transport.presented_lift[lift].view &&
           grind_transport.presented_lift[lift].view==grind_transport.epoch-1 &&
           grind_transport.presented_lift[lift].model==model){
            grind_render_stats[GRIND_RENDER_COMPARABLE_LIFT_DRAWS]++;
            if(grind_transport.presented_lift[lift].source==s->epoch)
                grind_render_stats[GRIND_RENDER_REPEATED_LIFT_DRAWS]++;
        }
        grind_transport.presented_lift[lift].view=grind_transport.epoch;
        grind_transport.presented_lift[lift].model=model;
        grind_transport.presented_lift[lift].source=s->epoch;
    });
    GRIND_RECORD(grind_render_stats[placement<31 ? GRIND_RENDER_USED_SIGNS:GRIND_RENDER_USED_LIFTS]++;
        if(s->epoch!=grind_transport.epoch)
            grind_render_stats[placement<31 ? GRIND_RENDER_HELD_SIGNS:GRIND_RENDER_HELD_LIFTS]++);
    return 1;
}
void stage_grind_lights_offer(Stage *stage,const float clip[16],const ObjectView *medium,
                              const GrindLight *sources,const unsigned *clocks,unsigned count)
{
    if(!stage || !stage->h || !stage->base || !sources || !clocks || count!=GRIND_LIGHT_GROUPS ||
       stage->h->n_obj!=GRIND_LIGHT_OBJECTS || stage->h->n_batch!=GRIND_LIGHT_OBJECTS)return;
    if(!(grind_transport.offer_targets&GRIND_LIGHTS_ON_ME))return;
    GrindPacketSlot *s=grind_writer(GRIND_LIGHTS_JOB);if(!s)return;
    if(grind_transport.stage!=stage){
        if(grind_transport.stage)return;
#ifdef __PSP__
        /* Stage reconstruction may replace the original index directory,
           batch contents or paged geometry before the first visual offer. */
        sceKernelDcacheWritebackRange(stage,sizeof *stage);
        sceKernelDcacheWritebackRange(stage->h,sizeof *stage->h);
        sceKernelDcacheWritebackRange(stage->obj,stage->h->n_obj*sizeof *stage->obj);
        sceKernelDcacheWritebackRange(stage->batch,stage->h->n_batch*sizeof *stage->batch);
        if(stage->native_mesh_indices)sceKernelDcacheWritebackRange(stage->native_mesh_indices,stage->h->n_batch*sizeof *stage->native_mesh_indices);
        if(stage->geometry)sceKernelDcacheWritebackRange(stage->geometry,stage->h->n_batch*sizeof *stage->geometry);
        for(unsigned n=0;n<stage->h->n_batch;n++){
            const JgsBatch *b=stage->batch+n;
            if(b->n_vert)sceKernelDcacheWritebackRange((void *)stage_batch_vertices(stage,b),b->n_vert*sizeof(JgsVert));
            if(b->n_idx)sceKernelDcacheWritebackRange((void *)stage_batch_indices(stage,b),b->n_idx*sizeof(unsigned short));
        }
#endif
        grind_transport.stage=stage;
    }
    GrindLightJob *j=s->data;
    int new_sources=j->stage!=stage;
    j->stage=stage;j->has_clip=clip!=NULL;
    j->widen_sides=!grind_transport.every_frame && clip;
    if(clip)memcpy(j->clip,clip,sizeof j->clip);
    j->count=count;j->medium=medium ? *medium:(ObjectView){0};
    if(new_sources)memcpy(j->sources,sources,sizeof j->sources);
    memcpy(j->clocks,clocks,sizeof j->clocks);
    j->depth_bias=stage_grind_lights_depth(stage);j->phase=0;
#if JGR_TEST_GRIND_ME != 1
    if(new_sources)grind_job_publish(j,grind_aligned(offsetof(GrindLightJob,admit)));
    else{
        grind_job_publish(j,grind_aligned(offsetof(GrindLightJob,sources)));
        size_t clock_line=offsetof(GrindLightJob,clocks)&~(size_t)63;
        grind_job_publish((unsigned char *)j+clock_line,grind_aligned(offsetof(GrindLightJob,admit)-clock_line));
    }
    size_t tail=offsetof(GrindLightJob,phase)&~(size_t)63;
    grind_job_publish((unsigned char *)j+tail,64);
#endif
    grind_submit(GRIND_LIGHTS_JOB);
}
const GrindLightJob *stage_grind_lights_view(const Stage *s)
{
    if(s && s==grind_transport.stage){
        grind_retire(GRIND_LIGHTS_JOB,0);
        GrindPacketPair *p=grind_transport.family+GRIND_LIGHTS_JOB;
        if(p->front>=0){
            GrindPacketSlot *slot=p->slots+p->front;const GrindLightJob *j=slot->data;
            if(slot->ready && j->stage==s){
                slot->pinned=1;
                GRIND_RECORD(for(unsigned i=0;i<j->count;i++)if(j->admit[i]){
                    grind_render_stats[GRIND_RENDER_USED_LIGHTS]++;
                    if(slot->epoch!=grind_transport.epoch)grind_render_stats[GRIND_RENDER_HELD_LIGHTS]++;
                });
                return j;
            }
        }
    }
    /* No completed list yet. Count a cold light view (actual group
       admission is only known after the worker has completed it). */
    GRIND_RECORD(grind_render_stats[GRIND_RENDER_COLD_LIGHT_VIEWS]++);return NULL;
}
void chars_grind_me_cancel(void)
{
    grind_transport.previous_targets=grind_transport.offer_targets=0;
    for(unsigned f=0;f<GRIND_VISUAL_JOBS;f++)grind_transport.family[f].write=-1;
#if JGR_TEST_GRIND_ME != 1
    for(unsigned f=0;f<GRIND_VISUAL_JOBS;f++)for(unsigned i=0;i<2;i++){
        unsigned ticket=grind_transport.family[f].slots[i].ticket;
        if(ticket)me_queue_cancel(ticket);
    }
#endif
}
void chars_grind_me_close(void)
{
    if(!grind_transport.allocation)return;
    chars_grind_me_cancel();
    int pinned=0;
    for(unsigned f=0;f<GRIND_VISUAL_JOBS;f++){
        grind_retire(f,1);
        for(unsigned i=0;i<2;i++)pinned|=grind_transport.family[f].slots[i].pinned;
    }
    if(pinned)gfx_wait_idle();
    free(grind_transport.allocation);memset(&grind_transport,0,sizeof grind_transport);
    GRIND_RECORD(grind_render_stats[GRIND_RENDER_MEMORY]=0);
}
static void forget_grind_me(const Chars *c)
{if(grind_transport.allocation && (grind_transport.banks[0]==c || grind_transport.banks[1]==c))chars_grind_me_close();}
#else
static void grind_me_frame_fenced(void){}
static void forget_grind_me(const Chars *bank){(void)bank;}
int chars_grind_me_open(unsigned budget){(void)budget;return 0;}
unsigned chars_grind_me_begin(const float view[16],const float planes[6][4],const float guard[6][4],
                              const CharLight *normal,const CharLight *cel,unsigned targets,unsigned every_frame,
                              const float clip[16])
{(void)view;(void)planes;(void)guard;(void)normal;(void)cel;(void)targets;(void)every_frame;(void)clip;return 0;}
void chars_grind_me_add(unsigned placement,const Chars *bank,unsigned model,const float root[16],
                        int motion,unsigned frame,const CharPose *pose,unsigned hidden_meshes,
                        const CharMaterialBounds *bounds,int use_guard,const void *cached_instance)
{(void)placement;(void)bank;(void)model;(void)root;(void)motion;(void)frame;(void)pose;
 (void)hidden_meshes;(void)bounds;(void)use_guard;(void)cached_instance;}
void chars_grind_me_kick(unsigned target){(void)target;}
int chars_grind_me_draw(unsigned placement,Chars *bank,unsigned model,unsigned pass,unsigned lift_frame)
{(void)placement;(void)bank;(void)model;(void)pass;(void)lift_frame;return 1;}
void chars_grind_me_forget_placement(unsigned p){(void)p;}
void chars_grind_me_cancel(void){}
void chars_grind_me_close(void){}
void stage_grind_lights_offer(Stage *s,const float clip[16],const ObjectView *medium,
                              const GrindLight *sources,const unsigned *clocks,unsigned count)
{(void)s;(void)clip;(void)medium;(void)sources;(void)clocks;(void)count;}
const GrindLightJob *stage_grind_lights_view(const Stage *s){(void)s;return NULL;}
#endif
