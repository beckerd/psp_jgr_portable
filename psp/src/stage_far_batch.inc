/* Join only consecutive city batches already admitted by the
   current view. Guard-safe city plans submit these complete index streams;
   no visibility decision, vertex, triangle order or material is changed.
   Alpha runs also retain their exact depth-write/decal state. Near/far
   ownership and instance boundaries remain barriers in either pass.
   The shared command-arena tail retains rebased indices, append-only until
   the existing GE fence. Cache pressure uses the ordinary renderer. */
#ifndef JGR_CITY_FAR_BATCH
#define JGR_CITY_FAR_BATCH 1
#endif
#ifndef JGR_CITY_ORDERED_BATCH
#define JGR_CITY_ORDERED_BATCH 1
#endif
static int far_batch_enabled=JGR_CITY_FAR_BATCH;
static int ordered_batch_enabled=JGR_CITY_ORDERED_BATCH;
static int stage_far_batch_eligible(const Stage *s,const StageDrawEntry *e,int texture,unsigned far,unsigned bias,int pass)
{
    if(e->mask || (e->flags&STAGE_DRAW_FAR)!=far || (e->flags&STAGE_DRAW_INSTANCE))return 0;
    const JgsBatch *b=s->batch+e->index;
    if(s->geometry && (s->geometry[e->index].vertices!=s->vert+b->vert_off ||
                       s->geometry[e->index].indices!=s->idx+b->idx_off))return 0;
    /* Window runs can use different depth offsets on opposite faces of a building. */
    if(stage_ranged_material(s,b))return 0;
    int key=stage_sampler_key(s,b);
    if(!savings_probe_far_texture(!!far,b->flags&JGS_B_NOTEX ? -2:b->tex))return 0;
    return key==texture && b->n_idx && b->n_idx%3==0 &&
        b->vert_off<=s->h->n_vert && b->n_vert<=s->h->n_vert-b->vert_off &&
        (!pass || (stage_decal_bias(s,b)==bias &&
                   (bias!=STAGE_ROOF_DEPTH_BIAS || !stage_exposed_roof(s,e->index)))) &&
        !stage_water_texture(s,b->tex) && !stage_gpu_texture_eligible(s,b);
}
static unsigned stage_far_batch_draw(Stage *s,unsigned at,int pass,int cullmode,
                                     const float planes[6][4],int *texture,int *two,unsigned *depth_bias)
{
#if JGR_GPU_FOCUS || JGR_GPU_REPLAY || JGR_CITY_HUNT || JGR_GEOMETRY_PROBE || JGR_CITY_SUBMISSION || JGR_CITY_CHAIN_PROBE
    (void)s;(void)at;(void)pass;(void)cullmode;(void)planes;(void)texture;(void)two;(void)depth_bias;return 0;
#else
    if(!far_batch_enabled || (!ordered_batch_enabled && pass) || cullmode || stage_flat || city_chain_enabled ||
       savings_probe_mode()==SAVINGS_CITY_UNBATCHED ||
       ge_schedule_city_direct() || fragment_owner!=s || !s->vert || !s->idx ||
       (s->geometry && !(s->grind_address && s->grind_address->contiguous)) || s->native_mesh_indices ||
       s->h->n_vert>65536u || source_render.owner!=s || !source_render.h || source_render.h->stage!=6 ||
       !city_plan_active(s,planes))return 0;
    const StageDrawEntry *first=stage_prepared.draw+(pass ? STAGE_DRAW_ENTRIES-1-at:at);
    if(first->mask || (!ordered_batch_enabled && !(first->flags&STAGE_DRAW_FAR)) || (first->flags&STAGE_DRAW_INSTANCE))return 0;
    const JgsBatch *b=s->batch+first->index;
    int key=stage_sampler_key(s,b);
    unsigned far=first->flags&STAGE_DRAW_FAR,bias=pass ? stage_decal_bias(s,b):0;
    unsigned short batches[32];unsigned count=0,indices=0,objects=0;
    for(unsigned i=at;i<stage_prepared.draw_count[pass] && count<32;i++) {
        const StageDrawEntry *e=stage_prepared.draw+(pass ? STAGE_DRAW_ENTRIES-1-i:i);
        if(((e->flags^first->flags)&STAGE_TOUR_FLAT) ||
           !stage_far_batch_eligible(s,e,key,far,bias,pass))break;
        unsigned n=s->batch[e->index].n_idx;
        if(indices+n>8190)break;
        batches[count++]=e->index;indices+=n;objects+=!!(e->flags&STAGE_DRAW_OBJECT);
    }
    if(count<2)return 0;
    CITY_SCOPE(s,CITY_INDICES);
    StageFragmentEntry *cached=NULL;
    unsigned bucket=(batches[0]*2654435761u)>>26;
    unsigned char *heads=fragment_cache-64;
    for(unsigned i=ordered_batch_enabled ? heads[bucket]:0;i<fragment_entries;) {
        StageFragmentEntry *e=fragment_entry(i);
        if(e->kind==1 && e->source==s->idx && e->far.count==count && e->far.indices==indices &&
           !memcmp(e->far.batches,batches,count*sizeof *batches)){cached=e;break;}
        i=ordered_batch_enabled ? e->far.next:i+1;
    }
    if(cached)profile.index_cache_hits++;
    else {
        unsigned bytes=(indices*2u+63u)&~63u;
        if(fragment_entries==fragment_slots || bytes>fragment_capacity-fragment_used){fragment_full=1;return 0;}
        unsigned slot=fragment_entries++;cached=fragment_entry(slot);
        cached->kind=1;cached->source=s->idx;cached->far.count=count;cached->far.indices=indices;
        cached->far.next=heads[bucket];heads[bucket]=(unsigned char)slot;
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
    if(stage_tour_flat)key=-2;
    if(*texture!=key) {
        if(key==-2)sceGuDisable(GU_TEXTURE_2D);
        else {if(*texture==-2)sceGuEnable(GU_TEXTURE_2D);stage_bind_material(s,key,texture);}
        *texture=key;
    }
    int target_two=bias!=STAGE_ROOF_DEPTH_BIAS;
    if(*two!=target_two){if(target_two)sceGuDisable(GU_CULL_FACE);else sceGuEnable(GU_CULL_FACE);*two=target_two;}
    }
    if(pass)stage_decal_apply(s,b,depth_bias);
    draw_indexed(s,s->vert,(const unsigned short *)cached->payload,indices);
    s->drawn_obj+=objects;profile.fast_triangles+=indices/3;profile.joined_draws+=count-1;
    return count;
#endif
}
