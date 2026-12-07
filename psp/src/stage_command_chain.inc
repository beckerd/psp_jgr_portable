/* Compile consecutive, currently guard-safe opaque batches into flat GE
   lists. Retain them while the prepared draw records remain identical;
   the camera matrices remain live GE state. Moving cameras can reuse these
   lists without reusing an old visibility or clipping decision.

   Each list contains the existing packet words, without per-batch RETs or
   CALLs. Clipped geometry, instances, alpha, water and mip materials retain
   the ordinary renderer. The first prefix has a geometry-only entry point
   for an already-bound material, preserving the original bind count. */
static int city_chain_enabled=JGR_CITY_CHAIN;
static unsigned city_chain_work[6],city_chain_live,city_chain_leased,city_replay_live;
void stage_chain_mode(int enabled){if(city_chain_enabled!=!!enabled)stage_replay_forget();city_chain_enabled=!!enabled;}
void stage_chain_totals(unsigned out[6]){memcpy(out,city_chain_work,sizeof city_chain_work);}
static void stage_chain_frame_begin(void){city_chain_live=city_replay_live=0;}
#if defined(__PSP__) || defined(JGR_TEST_STAGE_COMMANDS)
typedef struct {
    unsigned short first,count,word,first_words;
    short first_texture,last_texture;
    unsigned triangles,objects,binds,palette_bytes,hits,misses;
#if JGR_FPS_LOGGING
    unsigned far_triangles;
#endif
} StageChainRun;
typedef struct {
    const Stage *owner;const void *base;
    unsigned count,runs,used,valid,mipmaps,area_light;
    StageDrawEntry snapshot[STAGE_DRAW_ENTRIES];
    StageChainRun run[64];
    unsigned words[4096] __attribute__((aligned(64)));
} StageChainCache;
static StageChainCache city_chain_cache __attribute__((aligned(64)));
typedef char StageChainFits[(sizeof city_chain_cache+sizeof city_chain_work+128<=STAGE_CHAIN_BYTES)?1:-1];
static void stage_chain_forget(void){stage_replay_forget();city_chain_cache.owner=NULL;}
void *stage_chain_probe_memory(unsigned *bytes)
{
    if(city_chain_live || city_replay_live || city_chain_leased){*bytes=0;return NULL;}
    stage_chain_forget();city_chain_leased=1;*bytes=sizeof city_chain_cache.words;
    return city_chain_cache.words;
}
void stage_chain_probe_release(void){city_chain_leased=0;stage_chain_forget();}
static int stage_chain_eligible(const Stage *s,const StageDrawEntry *e)
{
    if(e->mask || (e->flags&STAGE_DRAW_INSTANCE) || e->index>=command_count)return 0;
    const JgsBatch *b=s->batch+e->index;
    if(stage_ranged_material(s,b) || (!(b->flags&JGS_B_NOTEX) && b->tex>32767))return 0;
    return b->n_idx && !stage_water_texture(s,b->tex) && !stage_live_texture_bind(s,b->tex);
}
static int stage_chain_build(Stage *s,StageChainCache *cache)
{
    cache->runs=cache->used=cache->valid=0;
    for(unsigned at=0;at<cache->count;) {
        unsigned first=at;
        while(at<cache->count && at-first<32 && stage_chain_eligible(s,cache->snapshot+at)){
            if(city_light_active && at!=first && stage_kogane_diffuse(s,cache->snapshot[at].index)!=
                                                  stage_kogane_diffuse(s,cache->snapshot[first].index))break;
            at++;
        }
        unsigned count=at-first;
        if(count<3){if(!count)at++;continue;}
        if(cache->runs==sizeof cache->run/sizeof *cache->run)return 0;
        StageChainRun *r=cache->run+cache->runs++;
        *r=(StageChainRun){.first=first,.count=count,.word=cache->used,.first_words=STAGE_COMMAND_PREFIX_WORDS};
        int texture=-1;
        for(unsigned i=first;i<at;i++) {
            const StageDrawEntry *e=cache->snapshot+i;const JgsBatch *b=s->batch+e->index;
            const unsigned *packet=command_packets[e->index];
            int target=stage_sampler_key(s,b);
            const unsigned *material=packet;
#if JGR_GRIND_TEXTURE_TOUR
            if(e->flags&STAGE_TOUR_FLAT){target=-2;material=tour_flat_prefix;}
#endif
            unsigned prefix=target==texture ? 0:stage_sampler_only(s,texture,target) ? 1:STAGE_COMMAND_PREFIX_WORDS;
            unsigned words=prefix+STAGE_COMMAND_WORDS-STAGE_COMMAND_PREFIX_WORDS-1;
            if(cache->used+words+1>sizeof cache->words/sizeof *cache->words)return 0;
            if(prefix==1)cache->words[cache->used++]=stage_sampler_word((unsigned)target/STAGE_SAMPLER_STRIDE);
            else if(prefix) {
                memcpy(cache->words+cache->used,material,prefix*4);cache->used+=prefix;
                if(target>=0) {
                    r->binds++;r->palette_bytes+=stage_material_palette_count(s,target)*32;
                    if(stage_material_in_vram(s,target))r->hits++;
                    else r->misses++;
                }
            }
            unsigned geometry=STAGE_COMMAND_WORDS-STAGE_COMMAND_PREFIX_WORDS-1;
            memcpy(cache->words+cache->used,packet+STAGE_COMMAND_PREFIX_WORDS,geometry*4);
            cache->used+=geometry;r->triangles+=b->n_idx/3;
#if JGR_FPS_LOGGING
            if(e->flags&STAGE_DRAW_FAR)r->far_triangles+=b->n_idx/3;
#endif
            r->objects+=!!(e->flags&STAGE_DRAW_OBJECT);
            if(i==first)r->first_texture=target;
            texture=target;
        }
        r->last_texture=texture;cache->words[cache->used++]=0x0b000000u;
    }
    if(cache->used)sceKernelDcacheWritebackRange(cache->words,cache->used*4);
    cache->valid=1;return 1;
}
static const StageChainCache *stage_chain_prepare(Stage *s,int pass,int cullmode,const float planes[6][4])
{
#if JGR_GPU_FOCUS || JGR_GPU_REPLAY || JGR_CITY_HUNT || JGR_GEOMETRY_PROBE || JGR_CITY_SUBMISSION
    (void)s;(void)pass;(void)cullmode;(void)planes;return NULL;
#else
    if(savings_probe_mode()!=SAVINGS_NORMAL || !city_chain_enabled || city_chain_leased || city_replay_live || pass || cullmode || stage_flat || command_cache_enabled<2 ||
       !command_material_valid || command_owner!=s || !city_plan_active(s,planes))return NULL;
    StageChainCache *cache=&city_chain_cache;unsigned count=stage_prepared.draw_count[0];
    city_chain_work[0]++;
    if(cache->owner==s && cache->base==s->base && cache->count==count && cache->mipmaps==(unsigned)stage_mipmaps_enabled &&
       cache->area_light==(unsigned)city_light_active &&
       !memcmp(cache->snapshot,stage_prepared.draw,count*sizeof *cache->snapshot)) {
        city_chain_work[1]++;return cache->valid ? cache:NULL;
    }
    /* A second city draw in one frame may not overwrite an earlier CALL.
       gfx_begin's existing fence makes rebuilding legal next frame. */
    if(city_chain_live)return NULL;
    cache->owner=s;cache->base=s->base;cache->count=count;cache->mipmaps=stage_mipmaps_enabled;cache->area_light=city_light_active;
    memcpy(cache->snapshot,stage_prepared.draw,count*sizeof *cache->snapshot);
    city_chain_work[2]++;stage_chain_build(s,cache);city_chain_work[5]+=cache->used;
    return cache->valid ? cache:NULL;
#endif
}
static unsigned stage_chain_draw(Stage *s,const StageChainCache *cache,unsigned *cursor,unsigned at,int *texture,int *two)
{
    if(!cache || *cursor>=cache->runs || cache->run[*cursor].first!=at)return 0;
    const StageChainRun *r=cache->run+(*cursor)++;
    stage_batch_light(s,s->batch+cache->snapshot[at].index);
    unsigned skip=*texture==r->first_texture && *two==1;
    if(!skip && *two==1 && stage_sampler_only(s,*texture,r->first_texture)){
        stage_sampler_apply((unsigned)r->first_texture);skip=1;
    }
    unsigned omitted=skip && r->first_texture>=0;
    unsigned hits=r->hits,misses=r->misses;
    if(omitted) {
        if(stage_material_in_vram(s,r->first_texture))hits--;
        else misses--;
    }
    {CITY_SCOPE(s,CITY_SUBMISSION);
     ge_submit_city_chain(cache->words+r->word+(skip ? r->first_words:0),r->count);}
    city_chain_live=1;city_chain_work[3]++;city_chain_work[4]+=r->count;
    s->drawn_obj+=r->objects;s->drawn_tris+=r->triangles;s->drawn_batches+=r->count;
#if JGR_FPS_LOGGING
    stage_geometry_far+=r->far_triangles;
#endif
    s->texswitch+=r->binds-omitted;texture_hits+=hits;texture_misses+=misses;
    if(palette_owner==s) {
        palette_work[0]+=r->binds-omitted;
        palette_work[1]+=r->palette_bytes-(omitted ? stage_material_palette_count(s,r->first_texture)*32:0);
    }
    profile.fast_triangles+=r->triangles;profile.draw_calls+=r->count;
    profile.cached_calls+=r->count;profile.material_calls+=r->count;
    *texture=r->last_texture;*two=1;return r->count;
}
#else
static void stage_chain_forget(void){stage_replay_forget();}
void *stage_chain_probe_memory(unsigned *bytes){*bytes=0;return NULL;}
void stage_chain_probe_release(void){}
typedef struct {int unused;} StageChainCache;
static const StageChainCache *stage_chain_prepare(Stage *s,int pass,int cullmode,const float planes[6][4])
{(void)s;(void)pass;(void)cullmode;(void)planes;return NULL;}
static unsigned stage_chain_draw(Stage *s,const StageChainCache *cache,unsigned *cursor,unsigned at,int *texture,int *two)
{(void)s;(void)cache;(void)cursor;(void)at;(void)texture;(void)two;return 0;}
#endif
