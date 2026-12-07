/* Retain only a completed city draw, after exact preparation reuse has
   established unchanged camera/source inputs. The unused chain arena owns
   the copied commands AND inline geometry. No previous GU-arena pointer may
   survive relocation. Cache writes happen only after the existing frame
   fence; a same-frame replay pins the arena until the next frame begin. */
static int city_replay_enabled=JGR_CITY_REPLAY;
static unsigned city_replay_work[8];
void stage_replay_totals(unsigned out[8]){memcpy(out,city_replay_work,sizeof city_replay_work);}
void stage_replay_mode(int enabled)
{if(city_replay_enabled!=!!enabled){stage_replay_forget();city_replay_enabled=!!enabled;}}
#ifdef __PSP__
#include "ge_retained_list.h"
typedef struct {
    const Stage *owner;unsigned generation,flags,water,lift,valid;
    unsigned *list;unsigned bytes,entries,tested,clipped;
    unsigned objects,triangles,batches,binds,fast,vertices,calls,cached,materials,joined;
    unsigned texture_hits,texture_misses,palette_loads,palette_bytes;
#if JGR_FPS_LOGGING
    unsigned far_triangles;
#endif
} StageReplay;
static StageReplay city_replay;
typedef char StageReplayBudgetFits[(sizeof(StageChainCache)+sizeof(StageReplay)+sizeof city_replay_work+
    sizeof city_chain_work+128<=STAGE_CHAIN_BYTES)?1:-1];
typedef struct {
    unsigned *start;unsigned hit,flags,water;
    StageProfile before;unsigned textures[2],palette[2];
} StageReplayCapture;
static void stage_replay_forget(void){city_replay.valid=0;}
static unsigned stage_replay_flags(void)
{
    /* The retained GE list includes both city passes. A filtered list is
       valid only for the same opaque/alpha policy. */
    unsigned mode=view_probe_mode();
    return (!!mesh_clipping)|((!!clip_reject_enabled)<<1)|((!!fragment_batching)<<2)|
        ((!!city_plan_enabled)<<3)|((!!city_partial_enabled)<<4)|((!!palette_enabled)<<5)|
        ((!!stage_mipmaps_enabled)<<6)|((!!screen_group_reject)<<7)|((unsigned)command_cache_enabled<<8)|
        ((!!stage_flat)<<15)|(savings_probe_mode()<<16)|
        ((unsigned)(mode==VIEW_NO_CITY_OPAQUE)<<26)|((unsigned)(mode==VIEW_NO_CITY_ALPHA)<<27)|
        ((unsigned)city_light_active<<28);
}
static StageReplayCapture stage_replay_begin(Stage *s,int bypass)
{
    StageReplayCapture capture={0};
#if JGR_GPU_FOCUS || JGR_GPU_REPLAY || JGR_CITY_HUNT || JGR_GEOMETRY_PROBE || JGR_CITY_SUBMISSION || JGR_DIAGNOSTICS || (JGR_GE_SCHEDULE_PROBE && !JGR_CITY_REPLAY_PROBE)
    (void)s;(void)bypass;return capture;
#else
    if(!city_replay_enabled || bypass || city_chain_enabled || city_chain_leased ||
       !stage_prepared.reused || !stage_prepared.retained || !stage_prepared.draw_valid ||
       source_render.owner!=s || command_owner!=s || !command_material_valid ||
       ge_schedule_city_direct() || stage_prepared.cullmode || (stage_flat && savings_probe_mode()!=SAVINGS_CITY_FLAT))return capture;
#if JGR_CITY_CHAIN_PROBE
    if(ge_schedule_hotspot_active)return capture;
#endif
    city_replay_work[0]++;
    capture.flags=stage_replay_flags();capture.water=water_surface.owner==s ? water_surface.frame:0;
    StageReplay *r=&city_replay;
    if(r->valid && r->owner==s && r->generation==prepare_generation &&
       r->flags==capture.flags && r->water==capture.water && r->lift==city_light_lift) {
        /* One SDK publication supplies the DIRECT-list id even when the
           preceding sky used only deferred submissions. End releases it. */
        ge_submit_city_chain(r->list,32);city_replay_live=1;capture.hit=1;city_replay_work[1]++;
        city_replay_work[5]+=r->entries;city_replay_work[6]+=r->tested;city_replay_work[7]+=r->clipped;
        s->drawn_obj=r->objects;s->drawn_tris=r->triangles;s->drawn_batches=r->batches;s->texswitch=r->binds;
        /* These describe GPU work still executed by the retained list.
           CPU classification/clip/plan counters deliberately remain zero. */
#if JGR_FPS_LOGGING
        stage_geometry_far=r->far_triangles;
#endif
        profile.fast_triangles+=r->fast;profile.clipped_vertices+=r->vertices;profile.draw_calls+=r->calls;
        profile.cached_calls+=r->cached;profile.material_calls+=r->materials;profile.joined_draws+=r->joined;
        texture_hits+=r->texture_hits;texture_misses+=r->texture_misses;
        palette_work[0]+=r->palette_loads;palette_work[1]+=r->palette_bytes;
        return capture;
    }
    if(city_replay_live)return capture;
    capture.start=gu_list->current;capture.before=profile;
    capture.textures[0]=texture_hits;capture.textures[1]=texture_misses;
    memcpy(capture.palette,palette_work,sizeof capture.palette);
    return capture;
#endif
}
static void stage_replay_end(Stage *s,const StageReplayCapture *capture)
{
    if(!capture->start)return;
    StageReplay *r=&city_replay;r->valid=0;
    unsigned *end=gu_list->current,bytes=(unsigned)((uintptr_t)end-(uintptr_t)capture->start);
    unsigned offset=((uintptr_t)capture->start&15u)/4;
    unsigned *output=city_chain_cache.words+offset;
    unsigned frame_bytes=(unsigned)((uintptr_t)end-(uintptr_t)gu_list->start)+gfx_list_available();
    unsigned used=ge_retained_copy(output,sizeof city_chain_cache.words-offset*4,capture->start,bytes,
        (uintptr_t)output,(uintptr_t)capture->start,(uintptr_t)gu_list->start,frame_bytes);
    if(!used){city_replay_work[3]++;return;}
    sceKernelDcacheWritebackRange(city_chain_cache.words,(used+offset*4+63u)&~63u);
    r->owner=s;r->generation=prepare_generation;r->flags=capture->flags;r->water=capture->water;
    r->lift=city_light_lift; /* Per-paint emission commands embed this sector's lift. */
    r->list=output;r->bytes=used;r->entries=stage_prepared.draw_count[0]+stage_prepared.draw_count[1];
    r->tested=profile.tested_triangles-capture->before.tested_triangles;
    r->clipped=profile.clipped_triangles-capture->before.clipped_triangles;
    r->objects=s->drawn_obj;r->triangles=s->drawn_tris;r->batches=s->drawn_batches;r->binds=s->texswitch;
#if JGR_FPS_LOGGING
    r->far_triangles=stage_geometry_far;
#endif
    r->fast=profile.fast_triangles-capture->before.fast_triangles;
    r->vertices=profile.clipped_vertices-capture->before.clipped_vertices;
    r->calls=profile.draw_calls-capture->before.draw_calls;r->cached=profile.cached_calls-capture->before.cached_calls;
    r->materials=profile.material_calls-capture->before.material_calls;r->joined=profile.joined_draws-capture->before.joined_draws;
    r->texture_hits=texture_hits-capture->textures[0];r->texture_misses=texture_misses-capture->textures[1];
    r->palette_loads=palette_work[0]-capture->palette[0];r->palette_bytes=palette_work[1]-capture->palette[1];
    r->valid=1;city_replay_work[2]++;city_replay_work[4]+=used;
}
#else
typedef struct {unsigned hit;} StageReplayCapture;
static void stage_replay_forget(void){}
static StageReplayCapture stage_replay_begin(Stage *s,int bypass)
{(void)s;(void)bypass;return (StageReplayCapture){0};}
static void stage_replay_end(Stage *s,const StageReplayCapture *capture){(void)s;(void)capture;}
#endif
