/* Join only consecutive opaque far-city batches already admitted by the
   current view. Guard-safe city plans submit these complete index streams;
   no visibility decision, vertex, triangle order or material is changed.
   The shared command-arena tail retains rebased indices, append-only until
   the existing GE fence. Cache pressure uses the ordinary renderer. */
#ifndef JGR_CITY_FAR_BATCH
#define JGR_CITY_FAR_BATCH 1
#endif
static int far_batch_enabled=JGR_CITY_FAR_BATCH;
static int stage_far_batch_eligible(const Stage *s,const StageDrawEntry *e,int texture)
{
    if(e->mask || !(e->flags&STAGE_DRAW_FAR) || (e->flags&STAGE_DRAW_INSTANCE))return 0;
    const JgsBatch *b=s->batch+e->index;
    int key=b->flags&JGS_B_NOTEX ? -2:b->tex;
    if(!savings_probe_far_texture(1,key))return 0;
    return key==texture && b->n_idx && b->n_idx%3==0 &&
        b->vert_off<=s->h->n_vert && b->n_vert<=s->h->n_vert-b->vert_off &&
        !stage_water_texture(s,b->tex) && !stage_gpu_texture_eligible(s,b);
}
static unsigned stage_far_batch_draw(Stage *s,unsigned at,int pass,int cullmode,
                                     const float planes[6][4],int *texture,int *two)
{
#if JGR_GPU_FOCUS || JGR_GPU_REPLAY || JGR_CITY_HUNT || JGR_GEOMETRY_PROBE || JGR_CITY_SUBMISSION || JGR_CITY_CHAIN_PROBE
    (void)s;(void)at;(void)pass;(void)cullmode;(void)planes;(void)texture;(void)two;return 0;
#else
    if(!far_batch_enabled || pass || cullmode || stage_flat || city_chain_enabled ||
       savings_probe_mode()==SAVINGS_CITY_UNBATCHED ||
       ge_schedule_city_direct() || fragment_owner!=s || s->geometry || s->native_mesh_indices || !s->vert || !s->idx ||
       s->h->n_vert>65536u || source_render.owner!=s || !source_render.h || source_render.h->stage!=6 ||
       !city_plan_active(s,planes))return 0;
    const StageDrawEntry *first=stage_prepared.draw+at;
    if(first->mask || !(first->flags&STAGE_DRAW_FAR) || (first->flags&STAGE_DRAW_INSTANCE))return 0;
    const JgsBatch *b=s->batch+first->index;
    int key=b->flags&JGS_B_NOTEX ? -2:b->tex;
    unsigned short batches[32];unsigned count=0,indices=0,objects=0;
    for(unsigned i=at;i<stage_prepared.draw_count[0] && count<32;i++) {
        const StageDrawEntry *e=stage_prepared.draw+i;
        if(!stage_far_batch_eligible(s,e,key))break;
        unsigned n=s->batch[e->index].n_idx;
        if(indices+n>8190)break;
        batches[count++]=e->index;indices+=n;objects+=!!(e->flags&STAGE_DRAW_OBJECT);
    }
    if(count<2)return 0;
    CITY_SCOPE(s,CITY_INDICES);
    StageFragmentEntry *cached=NULL;
    for(unsigned i=0;i<fragment_entries;i++) {
        StageFragmentEntry *e=fragment_entry(i);
        if(e->kind==1 && e->source==s->idx && e->far.count==count && e->far.indices==indices &&
           !memcmp(e->far.batches,batches,count*sizeof *batches)){cached=e;break;}
    }
    if(cached)profile.index_cache_hits++;
    else {
        unsigned bytes=(indices*2u+63u)&~63u;
        if(fragment_entries==fragment_slots || bytes>fragment_capacity-fragment_used){fragment_full=1;return 0;}
        cached=fragment_entry(fragment_entries++);
        cached->kind=1;cached->source=s->idx;cached->far.count=count;cached->far.indices=indices;
        memcpy(cached->far.batches,batches,count*sizeof *batches);
        cached->payload=(void *)(fragment_payload+fragment_used);fragment_used+=bytes;
        unsigned *out=cached->payload,offset=0,word=0;
        for(unsigned i=0;i<count;i++) {
            const JgsBatch *batch=s->batch+batches[i];
            const unsigned short *src=s->idx+batch->idx_off;
            for(unsigned k=0;k<batch->n_idx;k++,offset++) {
                unsigned index=src[k]+batch->vert_off;
                if(offset&1)out[offset/2]=word|(index<<16);else word=index;
            }
        }
        if(offset&1)out[offset/2]=word;
#if defined(__PSP__) || defined(JGR_TEST_STAGE_COMMANDS)
        sceKernelDcacheWritebackRange(out,bytes);
#endif
        profile.joined_index_bytes+=bytes;
    }
    {CITY_SCOPE(s,CITY_MATERIAL);
    if(*texture!=key) {
        if(key==-2)sceGuDisable(GU_TEXTURE_2D);
        else {if(*texture==-2)sceGuEnable(GU_TEXTURE_2D);bind_tex(s,key);}
        *texture=key;
    }
    if(*two!=1){sceGuDisable(GU_CULL_FACE);*two=1;}
    }
    draw_indexed(s,s->vert,(const unsigned short *)cached->payload,indices);
    s->drawn_obj+=objects;profile.fast_triangles+=indices/3;profile.joined_draws+=count-1;
    return count;
#endif
}
