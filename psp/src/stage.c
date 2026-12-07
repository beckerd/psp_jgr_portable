#include "game_trace.h"
#include "diagnostics.h"
#include "geometry_probe.h"
#include "ge_schedule_probe.h"
#include "savings_probe.h"
#include "grind_tour_filter.h"
#include "grind_texture_lod.h"
#if JGR_GRIND_VIEW_TRIALS
#include "grind_trial_sky.h"
#endif
#include "view_probe.h"
#include "gfx.h"
#include <pspkernel.h>
#include <pspgu.h>
#include <pspgum.h>
#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>
#include <string.h>
#include <stdint.h>
#include <float.h>
#include "stage_placed_draw.h"
#include "grind_light_job.h"
#include "grind_light_centers.h"
#include "object_view.h"
#include "asset_progress.h"
#include "hang.h"
#include "skyclip.h"
#include "clip_box_math.h"
#include "ge_submit.h"
#include "ge_writeback.h"
#include "ge_projection.h"
#ifdef __PSP__
#include "charanim_scope.h" /* chars_ge_light_reset */
#include "ge_list.h"
#endif
#include "stage_water.inc"
#include "stage_geometry.inc"

/* View-safe grouping saved ~2% of binds but added CPU work in the native
   submission benchmark. Keep it available for A/B checks, disabled in play. */
static int command_cache_enabled=2;
static int fragment_batching=1;
static int mesh_clipping=1;
static int clip_reject_enabled=1;
static int screen_group_reject=1;
static int visible_list_enabled=1;
static unsigned fragment_index_bytes;
static const Stage *fragment_owner;
static void fragment_cache_init(const Stage *s);
static void fragment_cache_forget(void);
static void stage_prepared_forget(void);
static void stage_frustum_forget(void);
static void stage_capture_forget(void);
static void point_cache_clear(const Stage *s);
static void stage_plan_clear(const Stage *s);
static void stage_chain_forget(void);
static void stage_chain_frame_begin(void);
static void stage_replay_forget(void);
static unsigned prepare_generation;
void stage_set_fragment_batching(int enabled){fragment_batching=enabled;}
static unsigned city_light_scale=0xffffffu,city_light_lift;
static int city_light_active,city_batch_diffuse;
static unsigned city_batch_emission;
void stage_city_light(unsigned scale,unsigned lift){city_light_scale=scale&0xffffffu;city_light_lift=lift&0xffffffu;}
void stage_clip_reject_mode(int enabled){clip_reject_enabled=!!enabled;}
void stage_visible_list_mode(int enabled)
{if(visible_list_enabled!=!!enabled){stage_prepared_forget();visible_list_enabled=!!enabled;}}
#ifdef JGR_STAGE_GROUPING
static int texture_grouping_enabled;
#endif
void stage_set_optimizations(int commands,int grouping)
{
    command_cache_enabled=commands;
#ifdef JGR_STAGE_GROUPING
    texture_grouping_enabled=grouping;
#else
    (void)grouping;
#endif
}
#if defined(__PSP__) || defined(JGR_TEST_STAGE_COMMANDS)
/* The installed SDK needs at most 13 material words, excluding RET.
   Seven geometry words end in RET. Keep each full packet 16-byte aligned;
   geometry-only CALL targets retain command-word alignment. */
#define STAGE_COMMAND_PREFIX_WORDS 13u
#define STAGE_COMMAND_WORDS 20u
#ifdef __PSP__
#define command_packets (*(unsigned (*)[STAGE_COMMAND_BYTES/(STAGE_COMMAND_WORDS*4u)][STAGE_COMMAND_WORDS])gfx_stage_command_memory())
#else
static unsigned command_packets[STAGE_COMMAND_BYTES/(STAGE_COMMAND_WORDS*4u)][STAGE_COMMAND_WORDS] __attribute__((aligned(64)));
#endif
static const Stage *command_owner;
static unsigned command_count;
static int command_material_valid=1;
#if JGR_GRIND_TEXTURE_TOUR
static unsigned tour_flat_prefix[STAGE_COMMAND_PREFIX_WORDS];
#endif
static unsigned *stage_command_writable(unsigned index)
{
#ifdef __PSP__
    return (void *)((uintptr_t)command_packets[index]|0x40000000u);
#else
    return command_packets[index];
#endif
}
static void cache_material(Stage *s,const JgsBatch *b,unsigned *packet);
static void cache_commands(Stage *s)
{
    gfx_wait_idle();stage_chain_forget();command_owner=NULL;command_count=0;command_material_valid=1;
    if(!s || !s->base)return;
    command_count=s->h->n_batch;
    if(command_count>sizeof command_packets/sizeof command_packets[0])command_count=sizeof command_packets/sizeof command_packets[0];
    /* The SDK writes GU lists through the uncached alias. Retire cached
       lines before writing ANY prefix/geometry words through that alias,
       or a later dirty-line eviction can overwrite real hardware commands. */
    sceKernelDcacheWritebackInvalidateRange(command_packets,sizeof command_packets);
#if JGR_GRIND_TEXTURE_TOUR
    if(command_count){
        /* The chain builder reuses this ordinary SDK-encoded flat material
           prefix. Slot zero is idle and gets its real commands below. */
        const JgsBatch flat={.flags=JGS_B_NOTEX};
        unsigned *scratch=stage_command_writable(0);
        cache_material(s,&flat,scratch);
        memcpy(tour_flat_prefix,scratch,sizeof tour_flat_prefix);
    }
#endif
    for(unsigned i=0;i<command_count;i++) {
        unsigned *packet=stage_command_writable(i);
        const JgsBatch *b=s->batch+i;unsigned *p=packet+STAGE_COMMAND_PREFIX_WORDS;
        cache_material(s,b,packet);
        uintptr_t idx=(uintptr_t)stage_batch_indices(s,b),v=(uintptr_t)stage_batch_vertices(s,b);
        p[0]=0x12000000u|GU_TEXTURE_32BITF|GU_COLOR_8888|GU_VERTEX_32BITF|GU_INDEX_16BIT|GU_TRANSFORM_3D;
        p[1]=0x10000000u|((idx>>8)&0xf0000);p[2]=0x02000000u|(idx&0xffffff);
        p[3]=0x10000000u|((v>>8)&0xf0000);p[4]=0x01000000u|(v&0xffffff);
        p[5]=0x04000000u|(GU_TRIANGLES<<16)|b->n_idx;p[6]=0x0b000000u;
    }
#ifdef __PSP__
    __asm__ volatile("sync" ::: "memory");
#endif
    command_owner=s;
    fragment_cache_init(s);
}
#endif

/* Caller has fenced GE execution. Room rendering borrows the packet
   storage; a later city load repopulates it with that city's addresses. */
void stage_forget_commands(void)
{
    fragment_cache_forget();
#if defined(__PSP__) || defined(JGR_TEST_STAGE_COMMANDS)
    command_owner=NULL;command_count=0;
#endif
}

#define STAGE_TEXTURE_CACHE_SLOTS 512
static const Stage *texture_owner;
static unsigned texture_palette_bytes(const Stage *s,unsigned texture)
{return s->texture_layout ? s->texture_layout[texture].palette_bytes:1024;}
static unsigned texture_storage_bytes(const Stage *s,unsigned texture)
{const JgsTex *t=s->tex+texture;return s->texture_layout ?
    stage_texture_storage(s->texture_layout+texture,t->w,t->h):1024+(unsigned)t->w*t->h;}
static unsigned texture_stride(const Stage *s,unsigned texture)
{return stage_texture_stride(s->tex[texture].w,s->texture_layout ? s->texture_layout[texture].packed4:0);}
static const unsigned char *texture_address(const Stage *s,const JgsTex *t,unsigned offset)
{return s->texture_parts ? s->texture_parts[t-s->tex]+(s->texture_layout && offset==t->off_pix ? texture_palette_bytes(s,(unsigned)(t-s->tex)):offset-t->off_clut):
    s->texture_data ? s->texture_data+(offset-s->h->off_pix):s->base+offset;}
static const unsigned char *texture_pixels[STAGE_TEXTURE_CACHE_SLOTS];
static unsigned texture_count,texture_bytes,texture_hits,texture_misses;
#include "stage_mips.inc"
#include "stage_palette.inc"
#include "stage_shibuya_window.inc"
#include "stage_grind_address.inc"
#include "stage_city_sampler.inc"
static unsigned stage_material_palette_count(const Stage *s,int key)
{return stage_palette_count(s,stage_sampler_texture(s,(unsigned)key));}
static int stage_material_in_vram(const Stage *s,int key)
{
    unsigned slot=stage_sampler_texture(s,(unsigned)key);
    return texture_owner==s && slot<STAGE_TEXTURE_CACHE_SLOTS && texture_pixels[slot];
}
#if defined(__PSP__) || defined(JGR_TEST_STAGE_COMMANDS)
static void cache_material(Stage *s,const JgsBatch *b,unsigned *packet)
{
    /* Ask the installed SDK to encode the exact material commands. Each
       prefix falls through to the ordinary geometry packet.
       Alpha/blend/depth state stays owned by the existing ordered passes.
       The longest prefix's RET lands on the first geometry word and is
       replaced immediately by cache_commands. Shorter prefixes use NOPs. */
    for(unsigned j=0;j<STAGE_COMMAND_PREFIX_WORDS;j++)packet[j]=0;
    sceGuStart(GU_CALL,packet);sceGuDisable(GU_CULL_FACE);
    if(b->flags&JGS_B_NOTEX)sceGuDisable(GU_TEXTURE_2D);
    else {
        const JgsTex *t=s->tex+b->tex;
        const unsigned char *pixels=texture_owner==s && b->tex<STAGE_TEXTURE_CACHE_SLOTS ? texture_pixels[b->tex]:NULL;
        sceGuEnable(GU_TEXTURE_2D);
        if(stage_mips.owner==s){sceGuTexMode(s->texture_layout && s->texture_layout[b->tex].packed4==2 ? GU_PSM_8888:s->texture_layout && s->texture_layout[b->tex].packed4==1 ? GU_PSM_T4:GU_PSM_T8,0,0,1);sceGuTexFilter(GU_LINEAR,GU_LINEAR);}
        if(texture_palette_bytes(s,b->tex))sceGuClutLoad(stage_palette_count(s,b->tex),pixels ? pixels-texture_palette_bytes(s,b->tex):texture_address(s,t,t->off_clut));
        sceGuTexImage(0,t->w,t->h,texture_stride(s,b->tex),pixels ? pixels:texture_address(s,t,t->off_pix));
    }
    unsigned bytes=(unsigned)sceGuFinish();
    if(bytes>(STAGE_COMMAND_PREFIX_WORDS+1u)*4u)command_material_valid=0;
    for(unsigned j=0;j<STAGE_COMMAND_PREFIX_WORDS;j++)if((packet[j]>>24)==0x0b)packet[j]=0;
    if(stage_sampler_owner==s && !(b->flags&JGS_B_NOTEX)) {
        /* TexMode and TexImage both flush the SDK texture cache. The final
           flush covers both and follows the image pointer. Use a spare word
           (or the earlier redundant flush) without growing the packet. */
        unsigned free_word=STAGE_COMMAND_PREFIX_WORDS,flush=STAGE_COMMAND_PREFIX_WORDS;
        for(unsigned j=0;j<STAGE_COMMAND_PREFIX_WORDS;j++) {
            if(!packet[j])free_word=j;
            if((packet[j]>>24)==0xcb){
                if(flush<STAGE_COMMAND_PREFIX_WORDS)free_word=flush;
                flush=j;
            }
        }
        if(free_word<STAGE_COMMAND_PREFIX_WORDS)packet[free_word]=stage_sampler_word(stage_sampler_mode(s,b));
        else command_material_valid=0;
    }
}
#endif
static void stage_visibility_forget(const Stage *s);
static void stage_render_forget(const Stage *s);
static void stage_sign_offsets_forget(const Stage *s);
static const Stage *grind_light_owner;
static GrindLightCenters grind_light_centers;
static void stage_load_light_centers(const Stage *s)
{
    grind_light_centers.count=0;
    FILE *f=fopen("data/cache/" GRIND_LIGHT_CENTER_FILE,"rb");if(!f)return;
    int valid=fread(&grind_light_centers,sizeof grind_light_centers,1,f)==1 && fgetc(f)==EOF && !ferror(f);
    fclose(f);
    valid=valid && !memcmp(grind_light_centers.magic,"GLC1",4) &&
        grind_light_centers.geometry_id==GRIND_LIGHT_GEOMETRY_ID &&
        grind_light_centers.count==s->h->n_obj &&
        grind_light_centers.checksum==grind_light_centers_checksum(&grind_light_centers);
    for(unsigned i=0;valid && i<s->h->n_obj;i++){
        const float *c=grind_light_centers.centers[i];const JgsObj *o=s->obj+i;
        float dx=c[0]-o->cx,dy=c[1]-o->cy,dz=c[2]-o->cz,r=o->r+.1f;
        valid=dx*dx+dy*dy+dz*dz<=r*r;
    }
    if(!valid)grind_light_centers.count=0;
}
static int stage_light_beyond_draw_depth(const JgsObj *o,unsigned idx,const float clip[16])
{
    /* Retail compares the transformed model-sphere center to 500 along the
       current view. Its center can differ substantially from the packed mesh
       mean. If an older installation lacks the optional centers, only reject
       when the entire bounding sphere lies beyond that plane. */
    const float *w=clip+12;
    if(idx<grind_light_centers.count){
        const float *c=grind_light_centers.centers[idx];
        return w[0]*c[0]+w[1]*c[1]+w[2]*c[2]+w[3]>500.f;
    }
    return w[0]*o->cx+w[1]*o->cy+w[2]*o->cz+w[3]-o->r>500.1f;
}
static const GrindLightJob *grind_light_job;
void stage_grind_lights_scope(const GrindLightJob *job){grind_light_job=job;}
int stage_grind_lights_depth(const Stage *s){return s && grind_light_owner==s;}
static void forget_textures(const Stage *s)
{
    if(grind_light_owner==s)grind_light_owner=NULL;
    if(palette_owner==s)palette_owner=NULL;
    stage_sign_offsets_forget(s);
    stage_capture_forget();
    stage_mip_forget(s);
    if(fragment_owner==s)fragment_cache_forget();
    stage_visibility_forget(s);
    stage_render_forget(s);
    if(texture_owner==s){texture_owner=NULL;texture_count=texture_bytes=0;}
#if defined(__PSP__) || defined(JGR_TEST_STAGE_COMMANDS)
    if(command_owner==s){command_owner=NULL;command_count=0;}
#endif
}
void stage_texture_profile(unsigned out[4])
{out[0]=texture_count;out[1]=texture_bytes;out[2]=texture_hits;out[3]=texture_misses;texture_hits=texture_misses=0;}
/* Pin the most frequently referenced texture bytes for the entire level.
   Remaining textures keep their resident main-RAM addresses. No frame-time
   uploads/eviction, texture resizing, or extra main-RAM pixel allocation. */
#include "stage_texture_usage.inc"
#include "stage_grind_facade_residency.inc"
static const unsigned *texture_usage_weights(const Stage *s)
{
#ifndef JGR_TEXTURE_RESIDENCY_REFERENCE
    unsigned key=2166136261u;
    for(unsigned i=0;i<s->h->off_vert;i++)key=(key^s->base[i])*16777619u;
    const StageTextureUsage facades[]={STAGE_GRIND_COMPACT_USAGE,STAGE_GRIND_SAMPLED_USAGE,STAGE_GRIND_SHELL_USAGE,STAGE_GRIND_DISTANCE_USAGE,STAGE_GRIND_FACADE_USAGE,STAGE_GRIND_FACADE_USAGE_LEGACY};
    for(unsigned i=0;i<sizeof facades/sizeof *facades;i++)
        if(key==facades[i].key && s->h->n_tex==facades[i].count)return facades[i].weight;
    for(unsigned i=0;i<sizeof stage_texture_usage/sizeof *stage_texture_usage;i++)
        if(stage_texture_usage[i].key==key && stage_texture_usage[i].count==s->h->n_tex)
            return stage_texture_usage[i].weight;
#else
    (void)s;
#endif
    return NULL; /* Unknown/rebuilt banks retain whole-stage selection. */
}
typedef struct {void *memory;unsigned capacity;StageTextureSet set;} StageTextureBudget;

static void select_texture_pins(Stage *s,void *memory,unsigned capacity,int gum_tutorial)
{
    texture_owner=NULL;texture_count=texture_bytes=0;memset(texture_pixels,0,sizeof texture_pixels);
    if(!s->base || !memory || ((uintptr_t)memory&15))return;
    unsigned count=s->h->n_tex<STAGE_TEXTURE_CACHE_SLOTS ? s->h->n_tex:STAGE_TEXTURE_CACHE_SLOTS;
    unsigned weight[STAGE_TEXTURE_CACHE_SLOTS]={0};
    for(unsigned i=0;i<s->h->n_obj;i++) {
        const JgsObj *o=s->obj+i;if(s->sky_explicit && (o->flags&JGS_O_SKY))continue;
        for(unsigned b=o->first_batch;b<o->first_batch+o->n_batch;b++) {
            const JgsBatch *batch=s->batch+b;
            if(!(batch->flags&JGS_B_NOTEX) && batch->tex<count)weight[batch->tex]+=batch->n_idx;
        }
    }
    const unsigned *usage=texture_usage_weights(s);
    if(usage)memcpy(weight,usage,count*sizeof *weight);
    if(usage==stage_texture_weight_6_glass) {
        /* Eight Grind Square rooftop triangles sample this brick window over
           a large screen area. Give it first choice of the existing VRAM. */
        weight[39]=UINT32_MAX;
    }
    if(gum_tutorial && usage==stage_texture_weight_1) {
        /* Projected pixel areas for the five most heavily sampled RAM textures
           across the six Gum records. Keep the stage-wide weights for all
           other surfaces, and fit the actual palette and mip storage below. */
        static const struct {unsigned texture,pixels;} coverage[]={
            {182,5253174},{37,4129170},{181,2288271},{184,2152263},{183,1815186}
        };
        for(unsigned i=0;i<sizeof coverage/sizeof *coverage;i++)
            weight[coverage[i].texture]+=coverage[i].pixels;
    }
    for(;;) {
        unsigned best=count,best_bytes=0;
        for(unsigned t=0;t<count;t++)if(weight[t] && !texture_pixels[t]) {
            const JgsTex *tx=s->tex+t;unsigned pixels=(unsigned)tx->w*tx->h,bytes=texture_storage_bytes(s,t);
            if(!pixels || (pixels&15) || tx->off_pix!=tx->off_clut+1024 || bytes>capacity-texture_bytes || (tx->off_pix&3) || (tx->off_clut&3))continue;
            if(best==count || (uint64_t)weight[t]*best_bytes>(uint64_t)weight[best]*bytes){best=t;best_bytes=bytes;}
        }
        if(best==count)break;
        texture_pixels[best]=(const unsigned char *)memory+texture_bytes+texture_palette_bytes(s,best);
        texture_bytes+=best_bytes;texture_count++;
    }
}
static void copy_texture_pin(unsigned char *dest,const unsigned char *clut,const unsigned char *pixels,unsigned bytes)
{
    /* VRAM is accessed through the uncached alias with aligned words. */
    volatile unsigned *out=(volatile unsigned *)dest;
    const unsigned *pal=(const unsigned *)clut,*tex=(const unsigned *)pixels;
    for(unsigned i=0;i<256;i++)out[i]=pal[i];
    for(unsigned i=0;i<bytes/4;i++)out[256+i]=tex[i];
}
void stage_cache_textures(Stage *s,void *memory,unsigned capacity)
{
    gfx_wait_idle();
    /* Direct-loaded pins are the only copy. Their addresses stay fixed
       until stage_free; just rebuild the geometry/material packets. */
    if(texture_owner && texture_owner!=s && texture_owner->texture_vram)return;
    stage_palette_prepare(s);
    if(!s->texture_vram) {
        select_texture_pins(s,memory,capacity,0);
        if(!s->base || !memory || ((uintptr_t)memory&15))return;
        for(unsigned t=0;t<s->h->n_tex && t<STAGE_TEXTURE_CACHE_SLOTS;t++)if(texture_pixels[t]) {
            const JgsTex *tx=s->tex+t;
            copy_texture_pin((unsigned char *)texture_pixels[t]-1024,
                texture_address(s,tx,tx->off_clut),texture_address(s,tx,tx->off_pix),(unsigned)tx->w*tx->h);
            asset_progress();
        }
        texture_owner=s;
    }
#if defined(__PSP__) || defined(JGR_TEST_STAGE_COMMANDS)
    cache_commands(s);
#endif
}
unsigned stage_release_pinned_texture_copies(Stage *s)
{
    if(texture_owner!=s || !s->texture_parts || s->texture_vram || !texture_count)return 0;
    gfx_wait_idle();
    uintptr_t first=UINTPTR_MAX;
    for(unsigned i=0;i<s->h->n_tex && i<STAGE_TEXTURE_CACHE_SLOTS;i++)if(texture_pixels[i]) {
        uintptr_t at=(uintptr_t)texture_pixels[i]-1024;if(at<first)first=at;
    }
    s->texture_vram=(const unsigned char *)first;s->texture_vram_bytes=texture_bytes;
    for(unsigned i=0;i<s->h->n_tex && i<STAGE_TEXTURE_CACHE_SLOTS;i++)if(texture_pixels[i]) {
        free(s->texture_parts[i]);s->texture_parts[i]=(unsigned char *)texture_pixels[i]-1024;
    }
    return texture_bytes;
}
static StageProfile profile;
static StagePrepareProfile prep_profile;
static int prepare_reuse_enabled=JGR_CITY_PREP_REUSE;
static unsigned prepare_reuse_work[6];
void stage_prepare_reuse_totals(unsigned out[6]){memcpy(out,prepare_reuse_work,sizeof prepare_reuse_work);}
void stage_prepare_reuse_mode(int enabled)
{if(prepare_reuse_enabled!=!!enabled){stage_prepared_forget();prepare_reuse_enabled=!!enabled;}}
void stage_prepare_totals(StagePrepareProfile *out){*out=prep_profile;}
void stage_profile_totals(StageProfile *out){*out=profile;}
void stage_profile_read(StageProfile *out)
{ *out=profile;profile=(StageProfile){0}; }
#include "stage_city_profile.inc"

#define STAGE_VISIBILITY_CACHE 4096
static int stage_batch_alpha(const Stage *s,const JgsBatch *b);
static int stage_distance_surface(const Stage *,const float [][3],unsigned);
#include "stage_gpu_focus.inc"
#include "stage_city_hunt.inc"
#include "stage_instances.inc"
#include "stage_visibility.inc"
#include "stage_render.inc"
static int stage_shibuya_prop_cull(const Stage *s,const JgsBatch *b)
{
    if(b->tex!=115 || stage_mips.owner!=s || !stage_mips.shibuya ||
       source_render.owner!=s || !source_render.h ||
       source_render.h->key!=0xcc6c6791u)return 0;
    /* Shibuya IT49/50/51. Their opaque base uses CNK 0x00/0x02 in both
       meshes. The 0x13/0x1b decoration batches on the same props keep
       both windings, as do unrelated batches sharing this atlas. */
    unsigned i=(unsigned)(b-s->batch);
    return (i>=1841 && i<=1884) || (i>=4349 && i<=4392);
}
static int stage_ranged_material(const Stage *s,const JgsBatch *b)
{return stage_window_batch(s,b) || stage_grind_wall_split(s,b) ||
    stage_shibuya_prop_cull(s,b) || stage_shibuya_window_batch(s,b);}
#include "stage_distance.inc"
#include "stage_frustum.inc"
#include "stage_ped_proxy.inc"
#include "stage_capture_state.inc"
static void stage_prepared_forget(void)
{
    prepare_generation++;city_planes_ready=0;
    stage_ped_proxy_forget();
    prepare_reuse_work[3]+=stage_prepared.retained!=0;
    /* Early preparation is a single draw's source-selection transaction.
       An abandoned preparation must not consume one-draw transition coverage. */
    if(stage_prepared.pending && source_render.owner==stage_prepared.owner)
        source_render.previous_special=stage_prepared.previous_special;
    stage_prepared.owner=NULL;stage_prepared.base=NULL;
    stage_prepared.ready=stage_prepared.pending=stage_prepared.building=stage_prepared.retained=0;
    stage_prepared.cone_count=0;
    stage_prepared.visible_count=stage_prepared.visible_valid=0;
    stage_prepared.draw_valid=0;
}
void stage_set_scenery_mode(int enabled)
{
    mesh_clipping=!!enabled;
}

#if JGR_GRIND_TOUR
static unsigned grind_tour_filter;
void grind_tour_set_filter(unsigned mode)
{
#if JGR_GRIND_TEXTURE_TOUR
    if(mode>GRIND_TOUR_FLAT_FAR_ALPHA &&
       (mode<GRIND_TOUR_FLAT_FAR_TEXTURE_BASE || mode>=GRIND_TOUR_FLAT_FAR_TEXTURE_BASE+STAGE_SAMPLER_STRIDE))
        mode=GRIND_TOUR_NORMAL;
#else
    if(mode>GRIND_TOUR_NO_FAR)mode=GRIND_TOUR_NORMAL;
#endif
    if(grind_tour_filter==mode)return;
    grind_tour_filter=mode;
    stage_capture_forget();stage_prepared_forget();stage_chain_forget();
}
/* Filter the admitted city geometry before command chains or merged batches
   can consume it. Source selection and occlusion stay identical across trials. */
static inline int stage_tour_hidden(const Stage *s,const JgsObj *o,const JgsBatch *b)
{
    if(!grind_tour_filter || !(o->flags&JGS_O_FAR) ||
       source_render.owner!=s || !source_render.h || source_render.h->stage!=6)return 0;
    if(grind_tour_filter==GRIND_TOUR_NO_FAR)return 1;
    if(!b || (b->flags&JGS_B_NOTEX))return 0;
    if(grind_tour_filter==GRIND_TOUR_NO_GLASS)return b->tex>=21 && b->tex<=23;
    return grind_tour_filter==GRIND_TOUR_NO_WINDOWS && (b->tex==34 || b->tex==39);
}
#else
#define stage_tour_hidden(s,o,b) 0
#endif

/* Flag the owning placement during admission. A texture can also be used
   by a prop or a near building at the same camera. Preserve source keys for
   ordering and joining; the override applies only to the final binding. */
#if JGR_GRIND_TEXTURE_TOUR
#define STAGE_TOUR_FLAT 8u
static unsigned stage_tour_flat;
static unsigned stage_tour_material(const Stage *s,const JgsObj *o,const JgsBatch *b,int pass)
{
    unsigned mode=grind_tour_filter;
    if(mode<GRIND_TOUR_FLAT_BUILDINGS || source_render.owner!=s || !source_render.h ||
       source_render.h->stage!=6 || !o->pad || o->pad>source_render.h->records || (b->flags&JGS_B_NOTEX))return 0;
    /* The S6M01 building-depth bank has the authored building trees in two
       contiguous runs. stage_render_load verifies every entry against the
       400-unit building records, which also identify buildings in older banks. */
    if(source_render.building_depth) {
        unsigned i=(unsigned)(o-s->obj),near=source_render.h->near_objects;
        const StageBuildingDepth *depth=source_render.building_depth;
        if(i>=depth->near_count && (i<near || i-near>=depth->far_count))return 0;
    } else if(source_render.record[o->pad-1].lod2!=400.f*400.f)return 0;
    if(mode==GRIND_TOUR_FLAT_BUILDINGS)return STAGE_TOUR_FLAT;
    if(!(o->flags&JGS_O_FAR))return 0;
    if(mode==GRIND_TOUR_FLAT_FAR_BUILDINGS ||
       mode==(pass ? GRIND_TOUR_FLAT_FAR_ALPHA:GRIND_TOUR_FLAT_FAR_OPAQUE) ||
       mode==GRIND_TOUR_FLAT_FAR_TEXTURE_BASE+(unsigned)b->tex)return STAGE_TOUR_FLAT;
    return 0;
}
#define STAGE_TOUR_SELECT(flags) (stage_tour_flat=(flags)&STAGE_TOUR_FLAT)
#else
#define STAGE_TOUR_FLAT 0u
#define stage_tour_flat 0
#define stage_tour_material(s,o,b,pass) 0u
#define STAGE_TOUR_SELECT(flags) ((void)0)
#endif

/* Most city strips use ordinary alpha. A handful of lights in the original
   combine source alpha with either the full destination or its alpha. The
   texture plus strip flags distinguish both users of Benten texture 108. */
static int stage_city_blend_dst(const Stage *s,const JgsBatch *b)
{
    if(source_render.owner==s && source_render.h) {
        switch(source_render.h->key) {
        case 0xcc6c6791u:
            if(b->tex==1 && b->flags==9)return GU_FIX;
            break;
        case 0xe9eefc31u:
            if(b->tex==8 || b->tex==35 || b->tex==126)return GU_FIX;
            if(b->tex==1 || b->tex==52 || (b->tex==108 && b->flags==9))return GU_DST_ALPHA;
            break;
        }
    }
    return GU_ONE_MINUS_SRC_ALPHA;
}
static void stage_blend_dst(int dst,int *current)
{
    if(*current==dst)return;
    sceGuBlendFunc(GU_ADD,GU_SRC_ALPHA,dst,0,dst==GU_FIX ? 0xffffff:0);
    *current=dst;
}

/* Only offline-verified surface overlays receive the paint depth treatment.
   Kogane's single roof strips overhang their siding by up to 1% of a
   triangle's projected area, paired strips by up to 0.1%. Keep biased
   depth out of the buffer so actors compare against the actual surface. */
enum {STAGE_ROOF_DEPTH_BIAS=8};
static unsigned stage_decal_bias(const Stage *s,const JgsBatch *b)
{
    unsigned i=(unsigned)(b-s->batch),bit=1u<<(i&7);
    if(!stage_decal_bits || visibility_owner!=s->base || !(b->flags&JGS_B_ALPHA) ||
       !(stage_decal_bits[i>>3]&bit))return 0;
    /* The long warehouse strips cross eight GE depth steps during the 540
       camera pan. Only use that tolerance on their certified siding. */
    if(stage_decal_bits==stage_decal_bits_2 && (stage_roof_bits_2[i>>3]&bit))return STAGE_ROOF_DEPTH_BIAS;
    return GE_DECAL_DEPTH_BIAS;
}
static void stage_decal_apply(const Stage *s,const JgsBatch *b,unsigned *current)
{
    unsigned bias=stage_decal_bias(s,b);
    if(bias==*current)return;
    CITY_SCOPE(s,CITY_MATERIAL);
    if(bias==STAGE_ROOF_DEPTH_BIAS)sceGuFrontFace(GU_CCW);
    else if(*current==STAGE_ROOF_DEPTH_BIAS)sceGuFrontFace(stage_prepared.cullmode==2 ? GU_CCW:GU_CW);
    sceGuDepthOffset(bias);sceGuDepthMask(bias ? GU_TRUE:GU_FALSE);*current=bias;
}
static void stage_decal_end(unsigned current)
{
    if(!current)return;
    CITY_SCOPE(NULL,CITY_MATERIAL);
    if(current==STAGE_ROOF_DEPTH_BIAS)sceGuFrontFace(stage_prepared.cullmode==2 ? GU_CCW:GU_CW);
    sceGuDepthOffset(0);sceGuDepthMask(GU_FALSE);
}

static const JgsVert *stage_exposed_roof(const Stage *s,unsigned batch)
{
    if((batch!=ROOF_NEAR_BATCH && batch!=ROOF_FAR_BATCH) ||
       stage_decal_key_2!=WAREHOUSE_OVERLAP_BANK || stage_decal_bits!=stage_decal_bits_2 || visibility_owner!=s->base ||
       stage_prepared.owner!=s || !stage_prepared.ready ||
       stage_object_mask_capacity(&stage_prepared)<=WAREHOUSE_FAR)return NULL;
    unsigned wall=stage_prepared.masks[WAREHOUSE_NEAR]>=0 ? WAREHOUSE_NEAR_END :
        stage_prepared.masks[WAREHOUSE_FAR]>=0 ? WAREHOUSE_FAR_END:0;
    if(!wall || (wall<stage_prepared.batch_capacity && stage_batch_masks()[wall]<0))return NULL;
    return roof_exposed[batch==ROOF_FAR_BATCH];
}

static void prepare_batch_bounds(Stage *s)
{
    stage_frustum_forget();
    if(!s->h->n_batch || s->h->n_batch>16384)return;
    /* The unused tail of the resident command arena can own city bounds.
       It is outside every cached packet and lives until the city retires.
       This avoids another 75 KiB heap allocation beside the new far meshes. */
#if defined(__PSP__) || defined(JGR_TEST_STAGE_COMMANDS)
    unsigned used=s->h->n_batch*sizeof command_packets[0];
    unsigned bytes=s->h->n_batch*sizeof *s->batch_bounds;
    if(s->texture_vram && used<=sizeof command_packets && bytes<=sizeof command_packets-used) {
        s->batch_bounds=(void *)((unsigned char *)command_packets+used);s->batch_bounds_borrowed=1;
    }else
#endif
    s->batch_bounds=malloc(s->h->n_batch*sizeof *s->batch_bounds);
    if(!s->batch_bounds)return;
    for(unsigned i=0;i<s->h->n_batch;i++) {
        const JgsBatch *b=s->batch+i;StageBatchBound *bound=s->batch_bounds+i;
        *bound=(StageBatchBound){0,0,0,INFINITY};
        if(!b->n_vert || b->vert_off>s->h->n_vert || b->n_vert>s->h->n_vert-b->vert_off ||
           b->idx_off>s->h->n_idx || b->n_idx>s->h->n_idx-b->idx_off)continue;
        /* Dense current-view scratch uses local indices directly. Certify
           them once while loading, before publishing a finite bound. */
        const unsigned short *indices=stage_batch_indices(s,b);
        for(unsigned j=0;j<b->n_idx;j++)if(indices[j]>=b->n_vert)goto next_bound;
        const JgsVert *vertices=stage_batch_vertices(s,b);
        float low[3]={INFINITY,INFINITY,INFINITY},high[3]={-INFINITY,-INFINITY,-INFINITY};
        for(unsigned j=0;j<b->n_vert;j++) {
            const JgsVert *v=vertices+j;float p[3]={v->x,v->y,v->z};
            for(int k=0;k<3;k++){if(!isfinite(p[k]))goto next_bound;if(p[k]<low[k])low[k]=p[k];if(p[k]>high[k])high[k]=p[k];}
        }
        float cx=(low[0]+high[0])*.5f,cy=(low[1]+high[1])*.5f,cz=(low[2]+high[2])*.5f;
        float dx=high[0]-low[0],dy=high[1]-low[1],dz=high[2]-low[2];
        float r=sqrtf(dx*dx+dy*dy+dz*dz)*.5f;
        r+=.05f+(fabsf(cx)+fabsf(cy)+fabsf(cz)+r)*1e-5f;
        *bound=(StageBatchBound){cx,cy,cz,r};
next_bound:;
    }
    /* The shared payload's local bounds are not world bounds. Only
       instanced objects need this second, load-time transform pass. */
    for(unsigned o=0;o<s->h->n_obj;o++) {
        const StageInstance *instance=stage_object_instance(s,o);if(!instance)continue;
        const JgsObj *object=s->obj+o;
        for(unsigned bi=object->first_batch;bi<object->first_batch+object->n_batch;bi++) {
            if(!isfinite(s->batch_bounds[bi].r))continue; /* No validated local box to transform. */
            const JgsBatch *batch=s->batch+bi;const JgsVert *vertices=stage_batch_vertices(s,batch);
            float low[3]={INFINITY,INFINITY,INFINITY},high[3]={-INFINITY,-INFINITY,-INFINITY};
            for(unsigned j=0;j<batch->n_vert;j++) {
                float p[3];stage_instance_point(instance,vertices+j,p);
                for(unsigned k=0;k<3;k++){if(p[k]<low[k])low[k]=p[k];if(p[k]>high[k])high[k]=p[k];}
            }
            float center[3],r=0;
            for(unsigned k=0;k<3;k++){center[k]=(low[k]+high[k])*.5f;float d=high[k]-low[k];r+=d*d;}
            r=sqrtf(r)*.5f;r+=.05f+(fabsf(center[0])+fabsf(center[1])+fabsf(center[2])+r)*1e-5f;
            s->batch_bounds[bi]=(StageBatchBound){center[0],center[1],center[2],r};
        }
    }
}

#include "stage_clip_groups.inc"
#include "stage_sign_offsets.inc"
#include "stage_graffiti_backings.inc"
#include "stage_mesh_reduce.inc"
#include "stage_water_mesh.inc"
#include "stage_native_mesh.inc"
#include "stage_zero_area.inc"
#include "stage_parked_shadows.inc"

static void release_stage_data(Stage *s)
{
    stage_free_grind_address(s);
    if(s->texture_parts){for(unsigned i=0;i<s->h->n_tex;i++) {
        uintptr_t p=(uintptr_t)s->texture_parts[i],v=(uintptr_t)s->texture_vram;
        if(!s->texture_vram || p<v || p-v>=s->texture_vram_bytes)free(s->texture_parts[i]);
    }free(s->texture_parts);}
    while(s->geometry_pages){StageGeometryPage *next=s->geometry_pages->next;free(s->geometry_pages);s->geometry_pages=next;}
    free(s->geometry);
    free(s->native_mesh_batches);
    free(s->native_mesh_indices);
    while(s->filtered_indices){StageFilteredIndices *next=s->filtered_indices->next;free(s->filtered_indices);s->filtered_indices=next;}
    free(s->object_passes);free(s->prop_draw_cache);free(s->texture_layout);
    free(s->vertex_data);free(s->index_data);free(s->texture_data);
    if(!s->batch_bounds_borrowed)free(s->batch_bounds);
    free(s->clip_groups);free(s->base);memset(s,0,sizeof *s);
}
static int read_stage_part(SceUID fd,unsigned char *p,unsigned bytes)
{
    while(bytes) {
        int n=sceIoRead(fd,p,bytes>ASSET_READ_CHUNK ? ASSET_READ_CHUNK:bytes);
        if(n<=0)return -3;
        p+=n;bytes-=n;asset_progress();
    }
    return 0;
}
static int stage_layout_valid(const JgsHeader *h,unsigned size)
{
    return !memcmp(h->magic,"JGS1",4) && h->off_tex>=sizeof *h &&
        !((h->off_tex|h->off_obj|h->off_batch|h->off_vert|h->off_idx|h->off_pix)&3) &&
        h->off_tex<=h->off_obj && h->off_obj<=h->off_batch && h->off_batch<=h->off_vert &&
        h->off_vert<=h->off_idx && h->off_idx<=h->off_pix && h->off_pix<=size &&
        h->n_tex<=(h->off_obj-h->off_tex)/sizeof(JgsTex) &&
        h->n_obj<=(h->off_batch-h->off_obj)/sizeof(JgsObj) &&
        h->n_batch<=(h->off_vert-h->off_batch)/sizeof(JgsBatch) &&
        h->n_vert<=(h->off_idx-h->off_vert)/sizeof(JgsVert) &&
        h->n_idx<=(h->off_pix-h->off_idx)/sizeof(unsigned short);
}

/* A complete texture section can still exceed the largest free heap span
   after credits. Geometry stays indexed and contiguous; each texture owns
   its original palette and swizzled pixels until the stage retires. */
static int read_stage_texture_parts(Stage *s,SceUID fd,const JgsHeader *h,unsigned size,StageTextureBudget budget,const char *path)
{
    void *pin_memory=budget.memory;unsigned pin_capacity=budget.capacity;
    if(h->n_tex && !(s->texture_parts=calloc(h->n_tex,sizeof *s->texture_parts)))return -2;
    StageMipPlan mip_plan={.fd=-1};int result=0;
    if(pin_memory) {
        s->obj=(JgsObj *)(s->base+h->off_obj);s->batch=(JgsBatch *)(s->base+h->off_batch);
        for(unsigned i=0;i<h->n_obj;i++)if(s->obj[i].first_batch>h->n_batch || s->obj[i].n_batch>h->n_batch-s->obj[i].first_batch)return -4;
        stage_mip_open(&mip_plan,s,path,pin_memory,pin_capacity,budget.set==STAGE_TEXTURE_LOVE);
        select_texture_pins(s,pin_memory,(pin_capacity&~15u)-(mip_plan.compact ? 0:mip_plan.bytes),budget.set==STAGE_TEXTURE_GUM);
        s->texture_vram=pin_memory;s->texture_vram_bytes=mip_plan.bytes ? pin_capacity:texture_bytes;
    }
    for(unsigned i=0;i<h->n_tex;i++) {
        const JgsTex *t=s->tex+i;unsigned pixels=(unsigned)t->w*t->h;
        if(t->off_clut<h->off_pix || t->off_clut>size || size-t->off_clut<1024 ||
           t->off_pix<t->off_clut+1024 || t->off_pix>size || pixels>size-t->off_pix ||
           ((t->off_pix-t->off_clut)&15)){result=-4;goto done;}
        unsigned bytes=t->off_pix-t->off_clut+pixels;
        int pinned=pin_memory && i<STAGE_TEXTURE_CACHE_SLOTS && texture_pixels[i];
        if(mip_plan.compact) {
            const StageTextureLayout *layout=s->texture_layout+i;
            unsigned slot=0;const StageMipRecord *record=NULL;
            for(unsigned j=0;j<mip_plan.count;j++)if(mip_plan.record[j].texture==i){record=mip_plan.record+j;slot=j+1;break;}
            unsigned lower=record ? record->bytes[0]+record->bytes[1]:0;
            unsigned storage=texture_storage_bytes(s,i);
            int prepared=mip_plan.prepared && record;
            unsigned char *raw=malloc(bytes+(prepared ? 0:lower)),*packed=memalign(64,(storage+63)&~63u);
            if(!raw || !packed){free(raw);free(packed);result=-2;goto done;}
            if(sceIoLseek(fd,t->off_clut,PSP_SEEK_SET)<0 || read_stage_part(fd,raw,bytes) ||
               (record && (sceIoLseek(mip_plan.fd,mip_plan.pixel_offset+record->offset[0],PSP_SEEK_SET)<0 || read_stage_part(mip_plan.fd,prepared ? packed:raw+bytes,lower)))) {
                free(raw);free(packed);result=-3;goto done;
            }
            if(t->off_pix!=t->off_clut+1024 || layout->base_key!=stage_mip_hash(raw,bytes)) {
                free(raw);free(packed);result=-4;goto done;
            }
            if(!prepared) {
                StageTextureLayout actual=stage_texture_plan(raw,pixels,raw+bytes,lower,!layout->packed4);
                if(actual.palette_bytes!=layout->palette_bytes || actual.packed4!=layout->packed4 || actual.levels!=layout->levels) {
                    free(raw);free(packed);result=-4;goto done;
                }
                stage_texture_pack(packed,layout,t->w,t->h,raw,raw+bytes);
            }
            free(raw);
            if(pinned) {
                volatile unsigned *dest=(volatile unsigned *)(texture_pixels[i]-layout->palette_bytes);
                for(unsigned at=0;at<storage/4;at++)dest[at]=((unsigned *)packed)[at];
                free(packed);packed=(unsigned char *)dest;
            }
            s->texture_parts[i]=packed;
            if(record) {
                stage_mips.slot[i]=(unsigned short)slot;
                unsigned offset=layout->palette_bytes+stage_texture_image_bytes(t->w,t->h,layout->packed4);
                stage_mips.levels[slot-1]=layout->levels;
                stage_mips.lower[slot-1]=packed+offset;
                stage_mips.bytes+=storage-offset;
                stage_mips.count++;
            }
            continue;
        }
        unsigned char *data=memalign(64,(bytes+63)&~63u);if(!data){result=-2;goto done;}
        if(!pinned)s->texture_parts[i]=data;
        if(sceIoLseek(fd,t->off_clut,PSP_SEEK_SET)<0 || read_stage_part(fd,data,bytes)) {
            if(pinned)free(data);
            result=-3;goto done;
        }
        stage_mip_load_texture(&mip_plan,i,data,bytes);
        if(pinned) {
            copy_texture_pin((unsigned char *)texture_pixels[i]-1024,data,data+t->off_pix-t->off_clut,pixels);
            free(data);s->texture_parts[i]=(unsigned char *)texture_pixels[i]-1024;
        }
    }
    if(pin_memory)texture_owner=s;
    if(mip_plan.bytes)JGR_GAME_TRACE("STAGE_MIPS textures=%u resident_bytes=%u source_bytes=%u pinned_bytes=%u\n",stage_mips.count,stage_mips.bytes,mip_plan.bytes,texture_bytes);
done:
    stage_mip_close(&mip_plan);return result;
}

static int read_stage_textures_separately(Stage *s,SceUID fd,const JgsHeader *h,unsigned size,StageTextureBudget budget,const char *path)
{
    unsigned lengths[3]={h->off_vert,h->off_idx-h->off_vert,h->off_pix-h->off_idx};
    unsigned char **parts[3]={&s->base,&s->vertex_data,&s->index_data};unsigned allocated=0;
    for(unsigned pass=0;pass<3;pass++) {
        unsigned best=3;
        for(unsigned j=0;j<3;j++)if(!(allocated&(1u<<j)) && (best==3 || lengths[j]>lengths[best]))best=j;
        allocated|=1u<<best;
        if(lengths[best] && !(*parts[best]=memalign(64,(lengths[best]+63)&~63u)))return -2;
    }
    if(sceIoLseek(fd,0,PSP_SEEK_SET)<0)return -3;
    for(unsigned j=0;j<3;j++)if(read_stage_part(fd,*parts[j],lengths[j]))return -3;
    s->h=(JgsHeader *)s->base;s->tex=(JgsTex *)(s->base+h->off_tex);
    return read_stage_texture_parts(s,fd,h,size,budget,path);
}

/* The PSP can have >8 MiB free after movie 29 without a 2.6 MiB geometry
   span. Pack consecutive whole batches into resident pages, retaining the
   exact index/vertex bytes and draw order. A batch never crosses a page;
   unusually large batches get their own allocation. No frame-time copies. */
static int read_stage_geometry_pages(Stage *s,SceUID fd,const JgsHeader *h,unsigned size,StageTextureBudget budget,const char *path)
{
    s->base=memalign(64,(h->off_vert+63)&~63u);if(!s->base)return -2;
    if(sceIoLseek(fd,0,PSP_SEEK_SET)<0 || read_stage_part(fd,s->base,h->off_vert))return -3;
    s->h=(JgsHeader *)s->base;s->tex=(JgsTex *)(s->base+h->off_tex);
    s->batch=(JgsBatch *)(s->base+h->off_batch);
    for(unsigned i=0;i<h->n_batch;i++) {
        const JgsBatch *b=s->batch+i;
        if(b->vert_off>h->n_vert || b->n_vert>h->n_vert-b->vert_off ||
           b->idx_off>h->n_idx || b->n_idx>h->n_idx-b->idx_off)return -4;
    }
    s->geometry=calloc(h->n_batch,sizeof *s->geometry);
    if(h->n_batch && !s->geometry)return -2;
    /* Packed banks share exact payload ranges across batches. Visit those
       ranges in file order, so fragmented loading keeps the same sharing
       instead of allocating another copy for each instance. */
    unsigned *order=malloc(h->n_batch*sizeof *order);if(!order)return -2;
    int result=0;
    for(unsigned kind=0;kind<2 && !result;kind++) {
        unsigned stride=kind ? 2:sizeof(JgsVert),offset=kind ? h->off_idx:h->off_vert;
        for(unsigned i=0;i<h->n_batch;i++) {
            unsigned at=kind ? s->batch[i].idx_off:s->batch[i].vert_off,j=i;
            while(j && (kind ? s->batch[order[j-1]].idx_off:s->batch[order[j-1]].vert_off)>at){order[j]=order[j-1];j--;}
            order[j]=i;
        }
        for(unsigned first=0;first<h->n_batch;) {
            const JgsBatch *b=s->batch+order[first];
            unsigned start=kind ? b->idx_off:b->vert_off,end=start+(kind ? b->n_idx:b->n_vert),last=first+1;
            while(last<h->n_batch) {
                b=s->batch+order[last];unsigned stop=(kind ? b->idx_off+b->n_idx:b->vert_off+b->n_vert);
                if(stop>end && (stop-start)*stride>128u*1024u)break;
                if(stop>end)end=stop;
                last++;
            }
            unsigned bytes=(end-start)*stride;
            StageGeometryPage *page=memalign(64,64+((bytes+63)&~63u));if(!page){result=-2;break;}
            page->next=s->geometry_pages;s->geometry_pages=page;
            page->offset=start;page->count=end-start;page->kind=kind;
            unsigned char *data=(unsigned char *)page+64;
            if(sceIoLseek(fd,offset+start*stride,PSP_SEEK_SET)<0 || read_stage_part(fd,data,bytes)){result=-3;break;}
            for(unsigned i=first;i<last;i++) {
                unsigned bi=order[i];b=s->batch+bi;
                if(kind)s->geometry[bi].indices=(unsigned short *)data+(b->idx_off-start);
                else s->geometry[bi].vertices=(JgsVert *)data+(b->vert_off-start);
            }
            first=last;asset_progress();
        }
    }
    free(order);if(result)return result;
    return read_stage_texture_parts(s,fd,h,size,budget,path);
}

static int stage_load_internal(Stage *s,const char *path,int separate_textures,StageTextureBudget budget)
{
    forget_textures(s);
    memset(s, 0, sizeof *s);
    SceUID fd = sceIoOpen(path, PSP_O_RDONLY, 0777);
    if (fd < 0) return -1;
    SceOff size = sceIoLseek(fd, 0, PSP_SEEK_END);
    sceIoLseek(fd, 0, PSP_SEEK_SET);
    JgsHeader header;int result=-4;
    if(size<(SceOff)sizeof header || size>0x02000000 ||
       read_stage_part(fd,(unsigned char *)&header,sizeof header) ||
       !stage_layout_valid(&header,(unsigned)size))goto failed;
    if(sceIoLseek(fd,0,PSP_SEEK_SET)<0){result=-3;goto failed;}
    if(separate_textures){result=read_stage_textures_separately(s,fd,&header,(unsigned)size,budget,path);goto loaded;}
#ifndef JGR_STAGE_SPLIT_ALLOC
    s->base=memalign(64,((unsigned)size+63)&~63u);
#endif
    if(s->base)result=read_stage_part(fd,s->base,(unsigned)size);
    else {
        /* A movie/level transition can leave enough total memory without
           one 6.5 MiB hole. Keep metadata, vertices, indices and texture
           bytes in separately aligned, immutable allocations. The file
           and all GE payloads remain identical. Largest blocks go first. */
        unsigned lengths[4]={header.off_vert,header.off_idx-header.off_vert,
            header.off_pix-header.off_idx,(unsigned)size-header.off_pix};
        unsigned char *parts[4]={0};unsigned allocated=0;
        result=-2;
        for(unsigned pass=0;pass<4;pass++) {
            unsigned best=4;
            for(unsigned j=0;j<4;j++)if(!(allocated&(1u<<j)) && (best==4 || lengths[j]>lengths[best]))best=j;
            allocated|=1u<<best;
            if(lengths[best] && !(parts[best]=memalign(64,(lengths[best]+63)&~63u))) {
                for(unsigned j=0;j<4;j++)free(parts[j]);
                JGR_GAME_TRACE("STAGE_ALLOC separate_textures section=%u bytes=%u\n",best,lengths[best]);
                result=read_stage_textures_separately(s,fd,&header,(unsigned)size,budget,path);
                goto loaded;
            }
        }
        s->base=parts[0];s->vertex_data=parts[1];s->index_data=parts[2];s->texture_data=parts[3];
        for(unsigned j=0;j<4;j++)if((result=read_stage_part(fd,parts[j],lengths[j])))goto failed;
    }
loaded:
    if(result==-2) {
        forget_textures(s);release_stage_data(s);
        result=read_stage_geometry_pages(s,fd,&header,(unsigned)size,budget,path);
        JGR_GAME_TRACE("STAGE_ALLOC geometry_pages result=%d batches=%u\n",result,header.n_batch);
    }
    if(result)goto failed;
    sceIoClose(fd);
    s->h = (JgsHeader *)s->base;
    s->tex = (JgsTex *)(s->base + s->h->off_tex);
    s->obj = (JgsObj *)(s->base + s->h->off_obj);
    s->batch = (JgsBatch *)(s->base + s->h->off_batch);
    s->vert = s->geometry ? NULL:(JgsVert *)(s->vertex_data ? s->vertex_data:s->base+s->h->off_vert);
    s->idx = s->geometry ? NULL:(unsigned short *)(s->index_data ? s->index_data:s->base+s->h->off_idx);
    for(unsigned i=0;i<s->h->n_obj;i++)if(s->obj[i].first_batch>s->h->n_batch || s->obj[i].n_batch>s->h->n_batch-s->obj[i].first_batch){forget_textures(s);release_stage_data(s);return -4;}
    for(unsigned i=0;i<s->h->n_batch;i++) {
        const JgsBatch *b=s->batch+i;
        if(b->vert_off>s->h->n_vert || b->n_vert>s->h->n_vert-b->vert_off || b->idx_off>s->h->n_idx || b->n_idx>s->h->n_idx-b->idx_off || (!(b->flags&JGS_B_NOTEX) && b->tex>=s->h->n_tex)){forget_textures(s);release_stage_data(s);return -4;}
    }
    if(stage_bind_instances(s)){forget_textures(s);release_stage_data(s);return -4;}
    for(unsigned i=0;i<s->h->n_tex;i++) {
        const JgsTex *t=s->tex+i;unsigned pixels=(unsigned)t->w*t->h;
        if(t->off_clut<s->h->off_pix || t->off_clut>(unsigned)size || (unsigned)size-t->off_clut<1024 ||
           t->off_pix<s->h->off_pix || t->off_pix>(unsigned)size || pixels>(unsigned)size-t->off_pix) {
            forget_textures(s);release_stage_data(s);return -4;
        }
    }
    /* Certify the original bank before the render-only shadow adjustment.
       Pedestrian blockers use the unchanged vehicle bodies. Build all
       optional render bounds from the final, adjusted vertices afterward. */
    stage_prepare_benten_awning(s);
    stage_prepare_grind_ads(s);
    stage_prepare_grind_address(s);
    stage_ped_proxy_bind(s);
    int shadows=stage_offset_parked_shadows(s,path);
    if(shadows && stage_ped_proxy_kind(s)==2)stage_bind_shibuya_bus_shadow(s);
    if(shadows)JGR_GAME_TRACE("PARKED_SHADOWS offset=%.3f models=%d\n",STAGE_PARKED_SHADOW_LIFT,shadows);
    if(s->h->n_obj==47 && s->h->n_batch==47 && s->h->n_tex==2 &&
       stage_geometry_fingerprint(s)==GRIND_LIGHT_GEOMETRY_ID){grind_light_owner=s;stage_load_light_centers(s);}
    stage_prepare_object_passes(s);prepare_batch_bounds(s);
    prepare_clip_groups(s);
    sceKernelDcacheWritebackAll();
    return 0;
failed:
    sceIoClose(fd);forget_textures(s);release_stage_data(s);return result;
}

int stage_load(Stage *s,const char *path){return stage_load_internal(s,path,0,(StageTextureBudget){0});}
int stage_load_city(Stage *s,const char *path){return stage_load_internal(s,path,1,(StageTextureBudget){0});}
int stage_load_mission_city_vram(Stage *s,const char *path,void *memory,unsigned capacity,StageTextureSet set)
{
    if(memory && ((uintptr_t)memory&15))return -4;
    if(texture_owner && texture_owner!=s && texture_owner->texture_vram)return -5;
    gfx_wait_idle();
    return stage_load_internal(s,path,1,(StageTextureBudget){memory,capacity,set});
}
int stage_load_city_vram(Stage *s,const char *path,void *memory,unsigned capacity)
{return stage_load_mission_city_vram(s,path,memory,capacity,0);}

/* -1: invisible, 0: wholly inside, otherwise intersected plane bits. */
static inline int sphere_clip_mask(const float planes[6][4], const JgsObj *o)
{
    int mask=0;
    for (int i = 0; i < 6; i++) {
        float d = planes[i][0] * o->cx + planes[i][1] * o->cy + planes[i][2] * o->cz + planes[i][3];
        if (d < -o->r) return -1;
        if (d < o->r) mask|=1<<i;
    }
    return mask;
}
static inline int batch_clip_mask(const float planes[6][4],const StageBatchBound *b)
{
    int mask=0;
    for(int i=0;i<6;i++) {
        float d=planes[i][0]*b->cx+planes[i][1]*b->cy+planes[i][2]*b->cz+planes[i][3];
        if(d < -b->r)return -1;
        if(d < b->r)mask|=1<<i;
    }
    return mask;
}

static int stage_resolve_guard_batch(const Stage *s,unsigned b,signed char *batches)
{
    int mask=batches[b];
    if(mask>=0 && (mask&STAGE_GUARD_PENDING))
        batches[b]=(signed char)(mask=batch_clip_mask(stage_prepared.guard,s->batch_bounds+b));
    return mask;
}

int stage_wall_view(const Stage *s,unsigned object,unsigned batch,StageWallView *out)
{
    if(!s->drawn_tris || !stage_prepared.ready || stage_prepared.pending || stage_prepared.owner!=s ||
       stage_prepared.base!=s->base || object>=stage_object_mask_capacity(&stage_prepared) ||
       batch>=stage_prepared.batch_capacity || stage_prepared.masks[object]<0)return 0;
    int mask=stage_resolve_guard_batch(s,batch,stage_batch_masks());
    int far=!!(s->obj[object].flags&JGS_O_FAR);
    unsigned mode=view_probe_mode();
    const JgsBatch *material=s->batch+batch;
    if(mask<0 || stage_tour_hidden(s,s->obj+object,material) || !savings_probe_city_draw(far,0) ||
       !savings_probe_far_texture(far,material->flags&JGS_B_NOTEX ? -1:material->tex) ||
       view_mode_hides(mode,VIEW_NO_CITY) || view_mode_hides(mode,VIEW_NO_CITY_OPAQUE))return 0;
    *out=(StageWallView){stage_prepared.planes,stage_prepared.guard,(unsigned)mask,stage_prepared.cullmode};
    return 1;
}

/* Clear only planes whose entire padded box is safely inside. Never add a
   rejection or make an uncertain/non-finite bound bypass the clipper. The
   margin covers bound storage and scalar/VFPU plane arithmetic rounding. */
static unsigned stage_guard_box_inside(const float planes[6][4],const float center[3],
                                       const float extent[3],unsigned mask)
{
    for(unsigned k=0;k<3;k++)
        if(!isfinite(center[k]) || !isfinite(extent[k]) || extent[k]<0)return mask;
    for(unsigned p=0;p<6;p++)if(mask&(1u<<p)) {
        const float *q=planes[p];
        float ax=q[0]*center[0],ay=q[1]*center[1],az=q[2]*center[2];
        float radius=fabsf(q[0])*extent[0]+fabsf(q[1])*extent[1]+fabsf(q[2])*extent[2];
        float distance=ax+ay+az+q[3];
        float margin=.1f+(32.f*FLT_EPSILON)*(1.f+fabsf(ax)+fabsf(ay)+fabsf(az)+fabsf(q[3])+radius);
        if(isfinite(distance) && isfinite(radius) && isfinite(margin) && distance-radius>margin)
            mask&=~(1u<<p);
    }
    return mask;
}

static float stage_screen_radius(const StageBatchBound *b)
{return b->r+.25f+2e-4f*(fabsf(b->cx)+fabsf(b->cy)+fabsf(b->cz)+b->r);}
/* Actual-view acceptance implies guard acceptance. Resolve those groups
   and fully invisible groups first, then visit guard bounds only for the
   remaining screen-edge crossings. No vertex/index reads in either pass. */
static int stage_screen_bound_mask(const ClipMathPlanes *planes,const StageBatchBound *b)
{
    float radius=stage_screen_radius(b);
    if(!isfinite(radius) || radius<0)return 63;
    profile.mesh_bound_tests++;
    return clip_math_sphere_mask(planes,&b->cx,radius);
}
static int stage_screen_group_mask(const Stage *s,const ClipMathPlanes *planes,const StageBatchBound *b)
{
    unsigned box=s->group_boxes ? s->group_boxes[b-s->group_bounds]:~0u;
    if(box==~0u)return stage_screen_bound_mask(planes,b);
    float center[3]={b->cx,b->cy,b->cz},extent[3];stage_group_unpack(box,extent);profile.mesh_bound_tests++;
    if(frustum_motion.owner==s && frustum_motion.base==s->base)
        return stage_frustum_group(1u+(unsigned)(b-s->group_bounds),planes,center,extent);
    if(!clip_math_box_visible(planes,center,extent))return -1;
    return (int)clip_math_box_guard(planes,center,extent,63);
}
static int stage_guard_group_mask(const Stage *s,const ClipMathPlanes *planes,const StageBatchBound *b,unsigned mask)
{
    unsigned box=s->group_boxes ? s->group_boxes[b-s->group_bounds]:~0u;
    profile.mesh_bound_tests++;
    if(box!=~0u) {
        float center[3]={b->cx,b->cy,b->cz},extent[3];stage_group_unpack(box,extent);
        mask=clip_math_box_guard(planes,center,extent,mask);if(!mask)return 0;
    }
    int m=clip_math_sphere_mask(planes,&b->cx,b->r);
    return m<0 ? -1:m&(int)mask;
}
static void mesh_screen_masks(const Stage *s,const float guard[6][4],const float visible[6][4],const StageBatchBound *groups,
                               const StageBatchBound *coarse,unsigned count,unsigned mask,signed char *out)
{
    ClipMathPlanes local;const ClipMathPlanes *packed=stage_draw_planes(visible,&local);
    RenderMathState math;render_math_begin(&math);clip_math_load(packed);
    unsigned crossing=0;
    for(unsigned i=0;i<count;) {
        if(coarse) {
            int m=stage_screen_group_mask(s,packed,coarse+i/2);
            if(m<=0){out[i++]=(signed char)m;if(i<count)out[i++]=(signed char)m;continue;}
        }
        unsigned end=i+(coarse ? 2:1);if(end>count)end=count;
        do {
            int m=stage_screen_group_mask(s,packed,groups+i);
            out[i++]=(signed char)m;crossing+=m>0;
        }while(i<end);
    }
    if(crossing) {
        packed=stage_draw_planes(guard,&local);clip_math_load(packed);
        for(unsigned i=0;i<count;) {
            unsigned end=i+(coarse ? 2:1);if(end>count)end=count;
            if(out[i]<=0 && (end==i+1 || out[i+1]<=0)){i=end;continue;}
            if(coarse) {
                const StageBatchBound *b=coarse+i/2;
                int m=stage_guard_group_mask(s,packed,b,mask);
                if(m<=0){do{if(out[i]>0)out[i]=(signed char)m;i++;}while(i<end);continue;}
            }
            do {
                if(out[i]>0) {
                    out[i]=(signed char)stage_guard_group_mask(s,packed,groups+i,mask);
                }
                i++;
            }while(i<end);
        }
    }
    render_math_end(&math);
}

/* Reuse the existing coarse/fine bounds, without more resident metadata.
   A coarse decision replaces two fine tests only when all geometry is
   accepted/rejected. Otherwise retain the original fine masks. Borrow the
   VFPU once for this batch; GU calls and polygon clipping run after restore. */
static void mesh_group_masks(const Stage *s,const float guard[6][4],const float visible[6][4],const StageBatchBound *groups,
                             const StageBatchBound *coarse,unsigned count,unsigned mask,signed char *out)
{
    if(screen_group_reject && clip_reject_enabled && visible) {
        mesh_screen_masks(s,guard,visible,groups,coarse,count,mask,out);return;
    }
    ClipMathPlanes local;const ClipMathPlanes *packed=stage_draw_planes(guard,&local);
    RenderMathState math;render_math_begin(&math);clip_math_load(packed);
    unsigned crossing=0;
    for(unsigned i=0;i<count;) {
        if(coarse) {
            const StageBatchBound *b=coarse+i/2;
            profile.mesh_bound_tests++;
            int m=clip_math_sphere_mask(packed,&b->cx,b->r);
            if(m>=0)m&=mask;
            if(m<=0){profile.mesh_coarse_decisions++;out[i++]=(signed char)m;if(i<count)out[i++]=(signed char)m;continue;}
        }
        unsigned end=i+(coarse ? 2:1);if(end>count)end=count;
        do {
            const StageBatchBound *b=groups+i;
            profile.mesh_bound_tests++;
            int m=clip_math_sphere_mask(packed,&b->cx,b->r);
            m=m<0 ? -1:m&(int)mask;
            out[i++]=(signed char)m;crossing+=m>0;
        } while(i<end);
    }
    /* Guard crossings need CPU inspection, but many of these groups are
       entirely outside the actual camera view. Reject them here instead
       of classifying their indices and rejecting their triangles one by
       one. Safe/guard-rejected groups incur no extra sphere tests. Reuse
       the bounds and the live VFPU scope; no new resident workspace.
       Inflate for rounding, including the GE's lower transform precision.
       Unknown/non-finite bounds remain on the existing clipping path. */
    if(clip_reject_enabled && visible && crossing) {
        packed=stage_draw_planes(visible,&local);clip_math_load(packed);
        for(unsigned i=0;i<count;i++)if(out[i]>0) {
            const StageBatchBound *b=groups+i;
            float radius=b->r+.25f+2e-4f*(fabsf(b->cx)+fabsf(b->cy)+fabsf(b->cz)+b->r);
            if(!isfinite(radius) || radius<0)continue;
            profile.mesh_bound_tests++;
            if(!clip_math_sphere_visible(packed,&b->cx,radius))out[i]=-1;
        }
    }
    render_math_end(&math);
}

#define VFMT (GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_INDEX_16BIT | GU_TRANSFORM_3D)

/* Selective GE clipping: a single corner outside the PSP's
   0..4096 screen-coordinate range can discard a whole road/wall triangle.
   Object visibility alone cannot prevent this. Use a conservative NDC +/-6
   guard region: at our maximum 480x272 viewport centered at 2048, this is
   x=608..3488, y=1232..2864, well inside the GE limit. The ending viewport
   is smaller. Keep ordinary off-screen triangles on the GE path; clip only
   guard/near/far crossings back to the actual frustum.
   Clip in world space so UV/color interpolation and GE perspective remain
   intact. Whole inside objects and contiguous inside triangles retain the
   original indexed path; only unsafe triangles need transient vertices. */
#include "stage_clip_planes.h"
#include "stage_point_cache.inc"
typedef struct { unsigned short index[256];unsigned char code[256],known[256],uncertain[256];StagePointReuse reuse; } ClipCache;
static unsigned vertex_code(ClipCache *cache,unsigned index,const JgsVert *vertices,
                            const float planes[6][4],unsigned mask)
{
    unsigned slot=index&255;
    if(cache->index[slot]==index && (cache->known[slot]&mask)==mask)return cache->code[slot]&mask;
    const JgsVert *v=vertices+index;unsigned code=0;
    for(unsigned remaining=mask&63u;remaining;remaining&=remaining-1) {
        unsigned p=(unsigned)__builtin_ctz(remaining);
        const float *q=planes[p];
        if(q[0]*v->x+q[1]*v->y+q[2]*v->z+q[3]<0)code|=1u<<p;
    }
    cache->index[slot]=index;cache->code[slot]=code;cache->known[slot]=mask;
    profile.classified_vertices++;profile.scalar_vertices++;return code;
}
/* No GU calls inside this bounded prepass. Multiple triangles share the
   original direct-mapped index cache and one set of saved VFPU registers.
   Single-plane batches retain their cheaper scalar expression. */
static void vertex_codes(ClipCache *cache,const unsigned short *indices,unsigned count,
                         const JgsVert *vertices,const ClipMathPlanes *packed,
                         unsigned mask,unsigned short *out,unsigned first,const float view[6][4])
{
    unsigned stamp=vfpu_profile_vertices_begin(),tested=0;
    RenderMathScope math={0};
    const StagePointEntry *entry=cache->reuse.entry;
    const unsigned short *runs=point_runs_enabled && entry ? entry->codes+entry->batch->n_vert:NULL;
    unsigned triangle=first/3;
    for(unsigned at=0;at<count;) {
        if(runs && runs[triangle]) {
            unsigned run=point_cache_run(&cache->reuse,triangle,(count-at)/3,mask,view);
            if(run) {
                /* Keep the bounded prepass and its saved VFPU context
                   intact across holes. The main loop skips these same
                   certified indices before it reads their output codes.
                   Planes/mask and entry ownership cannot change inside
                   this prepass, which contains no GU/GUM calls. */
                unsigned skipped=run&STAGE_RUN_LENGTH;
                at+=skipped*3;triangle+=skipped;continue;
            }
        }
        unsigned end=at+3;if(end>count)end=count;
        for(unsigned i=at;i<end;i++) {
            unsigned index=indices[i],slot=index&255;
            if(cache->index[slot]!=index || (cache->known[slot]&mask)!=mask) {
                const JgsVert *v=vertices+index;
                unsigned code;
                if(!point_cache_code(cache->reuse,index,mask,&code)) {
                    if(!math.active){render_math_scope_begin(&math);clip_math_load(packed);}
                    if(cache->reuse.entry && cache->reuse.exact) {
                        unsigned saved=clip_math_point_certificate(packed,&v->x,cache->reuse.entry->margin,cache->reuse.entry->mask);
                        cache->reuse.entry->codes[index]=(unsigned short)(saved|4096u);code=saved&mask;
                    } else code=clip_math_point_code(packed,&v->x,mask);
                    tested++;
                }
                cache->index[slot]=index;cache->code[slot]=code;cache->known[slot]=mask;
                unsigned saved=point_runs_enabled && cache->reuse.entry ? cache->reuse.entry->codes[index]:0;
                cache->uncertain[slot]=(saved&4096u) ? saved>>6:63u;
            }
            /* Carry the anchor's uncertainty through the existing prepass.
               Recording runs then needs no second index/point-cache walk. */
            out[i]=(cache->code[slot]&mask)|((cache->uncertain[slot]&mask)<<6);
        }
        at=end;triangle++;
    }
    render_math_scope_end(&math);vfpu_profile_vertices_end(stamp,tested);profile.classified_vertices+=tested;
}
static void draw_indexed(Stage *s,const JgsVert *vertices,const unsigned short *indices,unsigned count)
{
    if(!count)return;
    CITY_SCOPE(s,CITY_SUBMISSION);
    ge_submit_gum(GU_TRIANGLES,VFMT,count,indices,vertices);
    s->drawn_tris+=count/3;s->drawn_batches++;profile.draw_calls++;
}
/* Clipping one source triangle yields an ordered fan. For a fan with N
   triangles its N+2 corners are sufficient for the same GE triangle list.
   Record source boundaries so different fans never share attribute seams. */
typedef struct {unsigned char faces[192/3];unsigned count,corners;} StageClipFans;
static void stage_clip_fan_add(StageClipFans *fans,unsigned emitted)
{
    if(emitted) {
        unsigned count=emitted/3;
        fans->faces[fans->count++]=(unsigned char)count;
        fans->corners+=count+2;
    }
}
static int stage_clip_same_position(const JgsVert *a,const JgsVert *b)
{return a->x==b->x && a->y==b->y && a->z==b->z;}
static unsigned stage_clip_keep_fan(StageClipFans *fans,JgsVert *vertices,unsigned count)
{
    /* A near-endpoint intersection can round to the exact source position.
       Such a triangle covers zero samples. Keep each surviving run as its
       own fan, including any UV/color discontinuity across the collapsed edge. */
    unsigned kept=0,run=0;
    for(unsigned at=0;at<count;at+=3) {
        const JgsVert *v=vertices+at;
        if(stage_clip_same_position(v,v+1) || stage_clip_same_position(v+1,v+2) ||
           stage_clip_same_position(v,v+2)) {
            stage_clip_fan_add(fans,run);run=0;continue;
        }
        if(kept!=at)memcpy(vertices+kept,v,3*sizeof *v);
        kept+=3;run+=3;
    }
    stage_clip_fan_add(fans,run);return kept;
}
static void stage_clip_vertex(JgsVert *out,const JgsVert *v)
{
    /* Full-word stores to uncached list memory. */
    out->u=v->u;out->v=v->v;out->color=v->color;
    out->x=v->x;out->y=v->y;out->z=v->z;
}
static void draw_clipped(Stage *s,const JgsVert *vertices,unsigned count,StageClipFans *fans)
{
    if(!count)return;
    CITY_SCOPE(s,CITY_GEOMETRY);
    unsigned dense=count*sizeof(JgsVert),packed=fans->corners*sizeof(JgsVert)+count*sizeof(unsigned short);
    JgsVert *out=sceGuGetMemory(packed<dense ? packed:dense);
    unsigned short *indices=NULL;
    if(packed<dense) {
        indices=(unsigned short *)(out+fans->corners);
        unsigned first=0,at=0;
        for(unsigned i=0;i<fans->count;i++) {
            unsigned faces=fans->faces[i];
            stage_clip_vertex(out+first,vertices+at);
            stage_clip_vertex(out+first+1,vertices+at+1);
            for(unsigned j=0;j<faces;j++,at+=3) {
                stage_clip_vertex(out+first+j+2,vertices+at+2);
                indices[at]=(unsigned short)first;
                indices[at+1]=(unsigned short)(first+j+1);
                indices[at+2]=(unsigned short)(first+j+2);
            }
            first+=faces+2;
        }
    } else {
        for(unsigned i=0;i<count;i++)stage_clip_vertex(out+i,vertices+i);
    }
    {CITY_SCOPE(s,CITY_SUBMISSION);ge_submit_gum(GU_TRIANGLES,indices ? VFMT:(VFMT & ~GU_INDEX_16BIT),count,indices,out);}
    s->drawn_tris+=count/3;s->drawn_batches++;profile.draw_calls++;
    profile.clipped_vertices+=count;
    fans->count=fans->corners=0;
}
/* Rejected triangles split a source mesh into many indexed draws. Retain
   their surviving spans, in order, and join only the index stream. Vertices
   stay resident; real clipped geometry remains an ordering barrier. A lone
   span uses its original pointer with no copy. Bound transient list use. */
typedef struct {unsigned first,count;} StageIndexSpan;
typedef struct {StageIndexSpan span[32];unsigned count,indices,live_spans;} StageIndexRuns;
#include "stage_city_plan.inc"
/* Use only the otherwise unused command-arena tail, after all material
   packets and borrowed batch bounds. No new heap or vertex copy. Entries
   used by the current GE list stay pinned until gfx_begin's existing fence. */
typedef struct {
    const unsigned short *source;
    union {
        StageIndexRuns runs;
        struct {unsigned count,indices,next;unsigned short batches[32];} far;
    };
    unsigned *payload;unsigned kind;
} StageFragmentEntry;
static unsigned char *fragment_cache;
static unsigned fragment_slots,fragment_entries,fragment_used,fragment_capacity,fragment_full;
static unsigned char *fragment_payload;
static StageFragmentEntry *fragment_entry(unsigned i)
{return (StageFragmentEntry *)fragment_cache+i;}
void stage_frame_begin(void)
{
    stage_chain_frame_begin();
    stage_palette_frame_begin();
    city_plan_frame++;city_plan_budget=CITY_PLAN_VERTICES;city_plan_fresh_batch=NULL;
    city_frame_begin();
    stage_capture_forget();
    /* Retain CPU masks only after a completed, stable source transaction.
       Actors cannot consume the previous view until prepare_draw validates
       this frame's exact inputs. Moving bus proxies always start afresh. */
    if(prepare_reuse_enabled && stage_prepared.ready && !stage_prepared.pending && stage_prepared.retained) {
        stage_prepared.ready=0;stage_ped_proxy_forget();
    } else stage_prepared_forget();
    /* Append-only between fences: a later draw can never overwrite indices
       already referenced by an in-flight GE command, even on cache overflow. */
    if(fragment_full){stage_replay_forget();fragment_entries=fragment_used=fragment_full=0;
        if(fragment_cache)memset(fragment_cache-64,0xff,64);}
}
static void fragment_cache_forget(void)
{stage_chain_forget();stage_plan_clear(NULL);point_cache_forget();fragment_owner=NULL;fragment_cache=fragment_payload=NULL;fragment_slots=fragment_entries=fragment_used=fragment_capacity=fragment_full=0;}
static void fragment_cache_bind(const Stage *s,void *memory,unsigned bytes)
{
    fragment_cache_forget();
    /* More keys fit in large banks' unused command space. Small arenas keep
       their original slot count and minimum payload capacity. */
    unsigned slots=bytes>=64+64*sizeof(StageFragmentEntry)+16384+STAGE_POINT_CACHE_BYTES ? 64:32;
    /* A 64-byte index into the same arena avoids walking every retained
       clipping entry for each small city join. No extra allocation; the
       far-only metadata still fits inside the existing span union. */
    unsigned metadata=64+((slots*sizeof(StageFragmentEntry)+63u)&~63u);
    if(bytes<metadata+16384)return;
    if(bytes>=metadata+16384+STAGE_POINT_CACHE_BYTES) {
        bytes-=STAGE_POINT_CACHE_BYTES;
        point_cache_bind(s,(unsigned char *)memory+bytes,STAGE_POINT_CACHE_BYTES);
    }
    memset(memory,0xff,64);fragment_cache=(unsigned char *)memory+64;fragment_owner=s;fragment_slots=slots;
    fragment_payload=(unsigned char *)memory+metadata;fragment_capacity=bytes-metadata;
}
static void fragment_cache_init(const Stage *s)
{
    fragment_cache_forget();
#if defined(__PSP__) || defined(JGR_TEST_STAGE_COMMANDS)
    if(s->texture_vram) {
        unsigned used=(s->h->n_batch*(sizeof command_packets[0]+(s->batch_bounds_borrowed ? sizeof *s->batch_bounds:0))+63u)&~63u;
        if(used>sizeof command_packets)return;
        fragment_cache_bind(s,(unsigned char *)command_packets+used,sizeof command_packets-used);
    }
#else
    (void)s;
#endif
}
static StageFragmentEntry *fragment_cache_slot(const Stage *s,const unsigned short *indices,const StageIndexRuns *runs,int *hit)
{
    *hit=0;if(fragment_owner!=s)return NULL;
    for(unsigned i=0;i<fragment_entries;i++) {
        StageFragmentEntry *e=fragment_entry(i);
        if(!e->kind && e->source==indices && e->runs.count==runs->count && e->runs.indices==runs->indices &&
           !memcmp(e->runs.span,runs->span,runs->count*sizeof runs->span[0])) {
            *hit=1;return e;
        }
    }
    unsigned bytes=(runs->indices*2+63u)&~63u;
    if(fragment_entries==fragment_slots || bytes>fragment_capacity-fragment_used){fragment_full=1;return NULL;}
    StageFragmentEntry *e=fragment_entry(fragment_entries++);
    e->kind=0;e->source=indices;e->runs=*runs;e->payload=(void *)(fragment_payload+fragment_used);fragment_used+=bytes;
    return e;
}
static void flush_index_runs(Stage *s,const JgsVert *vertices,const unsigned short *indices,StageIndexRuns *runs)
{
    if(!runs->count)return;
    CITY_SCOPE(s,CITY_INDICES);
    unsigned bytes=(runs->indices*2+15)&~15u;
    if(runs->count>1 && runs->indices<=8190 && fragment_index_bytes+bytes<=64u*1024u) {
        /* Full word writes avoid read/modify/write through the uncached GU
           alias. Every halfword still follows the original primitive order. */
        int hit;StageFragmentEntry *entry=fragment_cache_slot(s,indices,runs,&hit);
        unsigned *out=entry ? entry->payload:sceGuGetMemory(bytes),word=0,at=0;
        if(!hit)for(unsigned r=0;r<runs->count;r++) {
            const StageIndexSpan *span=runs->span+r;
            const unsigned short *src=indices+span->first;unsigned left=span->count;
            if(at&1){out[at/2]=word|((unsigned)*src++<<16);at++;left--;}
            while(left>=2){out[at/2]=(unsigned)src[0]|((unsigned)src[1]<<16);src+=2;at+=2;left-=2;}
            if(left){word=*src;at++;}
        }
        if(!hit) {
            if(at&1)out[at/2]=word;
            profile.joined_index_bytes+=bytes;
#if defined(__PSP__) || defined(JGR_TEST_STAGE_COMMANDS)
            if(entry)sceKernelDcacheWritebackRange(out,(bytes+63u)&~63u);
#endif
        }
        if(!entry)fragment_index_bytes+=bytes;
        if(hit)profile.index_cache_hits++;
        profile.joined_draws+=runs->count-1;
        draw_indexed(s,vertices,(const unsigned short *)out,runs->indices);
    } else for(unsigned r=0;r<runs->count;r++)
        draw_indexed(s,vertices,indices+runs->span[r].first,runs->span[r].count);
    runs->count=runs->indices=0;
}
static void append_index_run(Stage *s,const JgsVert *vertices,const unsigned short *indices,
                             StageIndexRuns *runs,unsigned first,unsigned count)
{
    if(!count)return;
    if(!fragment_batching){draw_indexed(s,vertices,indices+first,count);return;}
    if(runs->count && runs->span[runs->count-1].first+runs->span[runs->count-1].count==first)
        runs->span[runs->count-1].count+=count;
    else {
        if(runs->count==32)flush_index_runs(s,vertices,indices,runs);
        runs->span[runs->count++]=(StageIndexSpan){first,count};
    }
    runs->indices+=count;
}
#include "stage_screen_groups.inc"
/* The wide GE guard accepts ordinary off-screen geometry. A triangle that
   crosses that guard may nevertheless lie wholly beyond a real screen edge.
   Reject using positions before allocating/copying/interpolating attributes.
   Scalar FPU math leaves any live clipping VFPU scope untouched. Keep the
   original multiplication order and a scale-dependent negative margin for
   rounding through earlier clipping planes; uncertain/non-finite cases use
   the unchanged clipper. No batch-bound assumption: instances use local
   vertices/planes while their stored batch bounds may be in world space. */
static inline int stage_triangle_trivially_outside(const JgsVert *a,const JgsVert *b,
                                                  const JgsVert *c,const float planes[6][4],
                                                  StagePointReuse *reuse,unsigned triangle)
{
    unsigned short *rejects=point_cache_rejects(reuse,planes);
    if(rejects && (rejects[triangle]&STAGE_RUN_KIND)==STAGE_RUN_SCREEN) {
        point_cache_record(reuse,triangle,STAGE_RUN_SCREEN);return 1;
    }
    for(unsigned p=0;p<4;p++) {
        const float *q=planes[p];
        float ax=q[0]*a->x,ay=q[1]*a->y,az=q[2]*a->z;
        float da=ax+ay+az+q[3];if(!(da<0))continue;
        float bx=q[0]*b->x,by=q[1]*b->y,bz=q[2]*b->z;
        float db=bx+by+bz+q[3];if(!(db<0))continue;
        float cx=q[0]*c->x,cy=q[1]*c->y,cz=q[2]*c->z;
        float dc=cx+cy+cz+q[3];if(!(dc<0))continue;
        float scale=1.f+fabsf(q[3])+fabsf(ax)+fabsf(ay)+fabsf(az)+
            fabsf(bx)+fabsf(by)+fabsf(bz)+fabsf(cx)+fabsf(cy)+fabsf(cz);
        float margin=(32.f*FLT_EPSILON)*scale;
        if(isfinite(margin) && da < -margin && db < -margin && dc < -margin) {
            if(rejects && reuse->view_exact) {
                float certificate=reuse->entry->margin+margin;
                if(da < -certificate && db < -certificate && dc < -certificate)
                    point_cache_record(reuse,triangle,STAGE_RUN_SCREEN);
            }
            return 1;
        }
    }
    return 0;
}
/* Share register preservation across at most 64 clip candidates. The
   existing output buffer and indexed spans still determine draw order.
   Every GU/GUM publication below ends the scope first: GUM may use VFPU.
   Classification may nest its own saved scope, so elapsed clipping scope
   time includes that work and must not be added to the vertex timer. */
typedef struct {
#if CLIP_MATH_VFPU && !defined(JGR_STAGE_CLIP_SCOPE_REFERENCE)
    RenderMathState math;
#endif
    unsigned active,stamp,vectors,triangles;
} StageClipScope;
static inline void stage_clip_scope_end(StageClipScope *scope)
{
#ifndef JGR_STAGE_CLIP_SCOPE_REFERENCE
    if(!scope->active)return;
#if CLIP_MATH_VFPU
    render_math_end(&scope->math);
#endif
    vfpu_profile_clip_end(scope->stamp,scope->vectors);scope->active=0;
#else
    (void)scope;
#endif
}
static unsigned stage_clip_triangle(StageClipScope *scope,const JgsVert tri[3],
                                    const float planes[6][4],JgsVert out[27])
{
#ifdef JGR_STAGE_CLIP_SCOPE_REFERENCE
    (void)scope;return skyclip_triangle(tri,planes,out);
#else
    if(!scope->active) {
        scope->stamp=vfpu_profile_clip_begin();scope->vectors=scope->triangles=0;
#if CLIP_MATH_VFPU
        render_math_begin(&scope->math);
#endif
        scope->active=1;
    }
    unsigned emitted=skyclip_triangle_inner(tri,planes,out,&scope->vectors);
    if(++scope->triangles==64)stage_clip_scope_end(scope);
    return emitted;
#endif
}
static void __attribute__((noinline)) draw_batch_clipped(Stage *s,const JgsBatch *batch,
    const float planes[6][4],const float guard[6][4],unsigned mask,unsigned first_index,unsigned end_index)
{
    const JgsVert *vertices=stage_batch_vertices(s,batch);
    const unsigned short *indices=stage_batch_indices(s,batch);
    ClipCache cache;
    cache.reuse=point_cache_batch(s,batch,vertices,planes,guard,mask);
    unsigned short codes[192];unsigned codes_start=0,codes_end=0;
    ClipMathPlanes packed;int codes_ready=0,vector_codes=cache.reuse.entry || !!(mask&(mask-1));
    /* Index 65535 cannot address a batch: n_vert itself is a ushort. */
    StageClipFans fans;fans.count=fans.corners=0;
    JgsVert clipped[192];unsigned used=0,start=0,inside=0;
    StageIndexRuns runs={0};
    StageClipScope clip_scope;clip_scope.active=0;
    const StageBatchBound *groups=NULL,*coarse=NULL;unsigned group_step=STAGE_CLIP_GROUP_INDICES,point_mask=mask;
    if(first_index==0 && end_index==batch->n_idx && s->clip_groups && s->clip_groups[batch-s->batch]!=~0u) {
        unsigned entry=s->clip_groups[batch-s->batch],ref=reference_group_count(s,batch);
        if(refined_clipping && (entry&STAGE_CLIP_REFINED)) {
            groups=s->group_bounds+(entry&~STAGE_CLIP_REFINED)+ref;group_step=96;
            if(ref)coarse=s->group_bounds+(entry&~STAGE_CLIP_REFINED);
        } else if(ref)groups=s->group_bounds+(entry&~STAGE_CLIP_REFINED);
    }
    /* n_idx is 16-bit; the finest groups contain 96 indices. */
    signed char group_masks[(65535u+95u)/96u];unsigned group_index=0;
    if(groups && mesh_clipping) {
        /* World-space city only. Transformed props/instances retain their
           existing local-space clipper and coordinate error budget. */
        const float (*group_view)[4]=stage_prepared.owner==s && planes==stage_prepared.planes ? planes:NULL;
        mesh_group_masks(s,guard,group_view,groups,coarse,(batch->n_idx+group_step-1)/group_step,mask,group_masks);
    }
    unsigned next_group=0;
    for(unsigned j=first_index;j+2<end_index;j+=3) {
        if(groups && j==next_group) {
            unsigned end=j+group_step;if(end>batch->n_idx)end=batch->n_idx;
            next_group=end;profile.tested_groups++;
            int group_mask=mesh_clipping ? group_masks[group_index++]:batch_clip_mask(guard,groups);
            if(!mesh_clipping)profile.mesh_bound_tests++;
            groups++;
            /* Keep newly recorded runs within the existing fixed group
               boundaries, so the next moving view reaches their starts. */
            cache.reuse.run_kind=0;
            point_mask=mask;
            if(refined_clipping && group_mask>=0) {
                point_mask=mask&(unsigned)group_mask;
                if(point_mask!=mask)profile.reduced_group_masks++;
                group_mask=(int)point_mask;
            }
            if(group_mask<=0) {
                if(!group_mask) {
                    if(used){stage_clip_scope_end(&clip_scope);draw_clipped(s,clipped,used,&fans);used=0;}
                    if(!inside)start=j;
                    inside+=end-j;profile.fast_triangles+=(end-j)/3;profile.accepted_groups++;
                } else {
                    if(inside){stage_clip_scope_end(&clip_scope);append_index_run(s,vertices,indices,&runs,start,inside);inside=0;}
                    profile.rejected_triangles+=(end-j)/3;profile.rejected_groups++;
                }
                j=end-3;continue;
            }
        }
        unsigned run=point_cache_run(&cache.reuse,j/3,((groups ? next_group:end_index)-j)/3,point_mask,planes);
        if(run) {
            unsigned count=(run&STAGE_RUN_LENGTH)*3;
            if((run&STAGE_RUN_KIND)==STAGE_RUN_INSIDE) {
                if(used){stage_clip_scope_end(&clip_scope);draw_clipped(s,clipped,used,&fans);used=0;}
                if(!inside)start=j;
                inside+=count;profile.fast_triangles+=count/3;
            } else {
                if(inside){stage_clip_scope_end(&clip_scope);append_index_run(s,vertices,indices,&runs,start,inside);inside=0;}
                profile.rejected_triangles+=count/3;
            }
            j+=count-3;continue;
        }
        /* Entirely certified batches do not initialize the scratch index
           cache or pack planes that they will never use. */
        if(!codes_ready) {
            memset(cache.index,0xff,sizeof cache.index);
            if(vector_codes)clip_math_prepare(&packed,guard);
            codes_ready=1;
        }
        profile.tested_triangles++;
        unsigned a,b,c;
        if(vector_codes && (cache.reuse.entry || (point_mask&(point_mask-1)))) {
            if(j>=codes_end) {
                codes_start=j;codes_end=j+sizeof codes/sizeof *codes;
                if(codes_end>end_index)codes_end=end_index;
                /* Do not classify triangles a later group test may skip. */
                if(groups && codes_end>next_group)codes_end=next_group;
                vertex_codes(&cache,indices+j,codes_end-j,vertices,&packed,point_mask,codes,j,planes);
            }
            a=codes[j-codes_start];b=codes[j-codes_start+1];c=codes[j-codes_start+2];
        } else {
            a=vertex_code(&cache,indices[j],vertices,guard,point_mask);
            b=vertex_code(&cache,indices[j+1],vertices,guard,point_mask);
            c=vertex_code(&cache,indices[j+2],vertices,guard,point_mask);
        }
        if(!((a|b|c)&63u)) {
            point_cache_record_guard(&cache.reuse,j/3,point_mask,(a|b|c)|((a&b&c&63u)<<12));
            if(used){stage_clip_scope_end(&clip_scope);draw_clipped(s,clipped,used,&fans);used=0;}
            if(!inside)start=j;
            inside+=3;profile.fast_triangles++;continue;
        }
        if(inside){stage_clip_scope_end(&clip_scope);append_index_run(s,vertices,indices,&runs,start,inside);inside=0;}
        if(a&b&c&63u){point_cache_record_guard(&cache.reuse,j/3,point_mask,(a|b|c)|((a&b&c&63u)<<12));profile.rejected_triangles++;continue;}
        /* A clipped triangle produces at most 27 vertices. Keep bounded
           scratch and preserve primitive order, including alpha batches. */
        if(used+27>192){stage_clip_scope_end(&clip_scope);draw_clipped(s,clipped,used,&fans);used=0;}
        profile.clipped_triangles++; /* guard-crossing candidates, including early rejects */
        if(clip_reject_enabled) {
            profile.clip_reject_tests++;
            if(stage_triangle_trivially_outside(vertices+indices[j],vertices+indices[j+1],vertices+indices[j+2],planes,&cache.reuse,j/3)) {
                profile.clip_reject_hits++;continue;
            }
        }
        JgsVert tri[3]={vertices[indices[j]],vertices[indices[j+1]],vertices[indices[j+2]]};
        unsigned emitted=stage_clip_triangle(&clip_scope,tri,planes,clipped+used);
        emitted=stage_clip_keep_fan(&fans,clipped+used,emitted);
        if(emitted && runs.count){stage_clip_scope_end(&clip_scope);flush_index_runs(s,vertices,indices,&runs);}
        used+=emitted;
    }
    stage_clip_scope_end(&clip_scope);
    append_index_run(s,vertices,indices,&runs,start,inside);
    flush_index_runs(s,vertices,indices,&runs);
    draw_clipped(s,clipped,used,&fans);
}

#include "stage_partial_draw.inc"
static void __attribute__((noinline)) draw_exposed_roof(Stage *s,const JgsVert exposed[4],
    const unsigned short indices[6],const float planes[6][4],unsigned mask)
{
    if(!mask){draw_indexed(s,exposed,indices,6);profile.fast_triangles+=2;return;}
    StageClipScope scope={0};StageClipFans fans={0};JgsVert clipped[54];unsigned count=0;
    for(unsigned i=0;i<6;i+=3) {
        JgsVert tri[3]={exposed[indices[i]],exposed[indices[i+1]],exposed[indices[i+2]]};
        unsigned n=stage_clip_triangle(&scope,tri,planes,clipped+count);
        count+=stage_clip_keep_fan(&fans,clipped+count,n);
    }
    stage_clip_scope_end(&scope);draw_clipped(s,clipped,count,&fans);
}
static void draw_batch_default_geometry(Stage *s,const JgsBatch *batch,const float planes[6][4],const float guard[6][4],unsigned mask,int plan_checked)
{
    const JgsVert *vertices=stage_batch_vertices(s,batch);
    const unsigned short *indices=stage_batch_indices(s,batch);
    const JgsVert *exposed=stage_exposed_roof(s,(unsigned)(batch-s->batch));
    if(exposed){draw_exposed_roof(s,exposed,indices,planes,mask);return;}
    StageIndexRuns screen;
    int planned=plan_checked ? 0:city_plan_runs(s,batch,planes,mask,&screen);
    if(planned==2){draw_city_partial(s,batch,planes,guard,mask,&screen);return;}
    if(planned) {
        if(screen.indices!=batch->n_idx) {
            profile.fast_triangles+=screen.indices/3;
            flush_index_runs(s,vertices,indices,&screen);return;
        }
        mask=0;
    }
    if(!mask) {
        if(stage_screen_runs(s,batch,planes,&screen)) {
            profile.fast_triangles+=screen.indices/3;
            flush_index_runs(s,vertices,indices,&screen);return;
        }
        profile.fast_triangles+=batch->n_idx/3;
#if defined(__PSP__) || defined(JGR_TEST_STAGE_COMMANDS)
        if(command_cache_enabled && command_owner==s && (unsigned)(batch-s->batch)<command_count && batch->n_idx) {
            CITY_SCOPE(s,CITY_SUBMISSION);
            sceGumUpdateMatrix();ge_submit_call(command_packets[batch-s->batch]+STAGE_COMMAND_PREFIX_WORDS);
            s->drawn_tris+=batch->n_idx/3;s->drawn_batches++;profile.draw_calls++;profile.cached_calls++;return;
        }
#endif
        draw_indexed(s,vertices,indices,batch->n_idx);return;
    }
    if(draw_city_current(s,batch,planes,guard,mask))return;
    draw_batch_clipped(s,batch,planes,guard,mask,0,batch->n_idx);
}
/* Each span keeps the source index order. Looking through a building sees
   the reverse of its window and needs the opposite hardware depth offset.
   Mixed batches keep projecting, unsupported faces at their original depth. */
static int stage_window_sign(unsigned run)
{
    const float *p=stage_window_planes[run],*eye=source_render.eye;
    if(stage_window_run[run]<0)return 0;
    float d=p[0]*eye[0]+p[1]*eye[1]+p[2]*eye[2]+p[3];
    unsigned set=stage_window_occluder_set[run];
    if(d>0.f && set){
        if(stage_prepared.owner!=source_render.owner || !stage_prepared.ready)return 0;
        const unsigned short *blockers=stage_window_occluders+set;
        for(unsigned i=1;i<=blockers[0];i++)
            if(blockers[i]>=stage_object_mask_capacity(&stage_prepared) || stage_prepared.masks[blockers[i]]>=0)return 0;
    }
    return (d>0.f)-(d<0.f);
}
static void stage_window_depth_state(const JgsBatch *batch,int bias)
{
    sceGuDepthOffset(bias);
    /* Reflections already wrote the real wall depth. Leaving that depth
       lets nearer signs draw over glass even when a window ties on the GE. */
    if(batch->flags&JGS_B_ALPHA)sceGuDepthMask(bias ? GU_TRUE:GU_FALSE);
}
static void draw_batch_geometry(Stage *s,const JgsBatch *b,const float planes[6][4],
    const float guard[6][4],unsigned mask,int plan_checked)
{
    if(stage_shibuya_window_batch(s,b)){
        /* Source UVs are signed 8.8. The common city converter divided by
           255, so compensate while halving U for the doubled period. */
        sceGuTexScale(255.f/512.f,255.f/256.f);
        draw_batch_default_geometry(s,b,planes,guard,mask,plan_checked);
        sceGuTexScale(1.f,1.f);
        return;
    }
    if(!stage_prepared.cullmode && stage_shibuya_prop_cull(s,b)){
        /* The original retains counter-clockwise faces in screen space.
           Let the GE apply this after clipping for the live camera. */
        sceGuFrontFace(GU_CCW);sceGuEnable(GU_CULL_FACE);
        draw_batch_default_geometry(s,b,planes,guard,mask,plan_checked);
        sceGuDisable(GU_CULL_FACE);sceGuFrontFace(GU_CW);
        return;
    }
    unsigned run=stage_window_batch(s,b),split=stage_grind_wall_split(s,b);
    if(!split && (!run || source_render.owner!=s || !source_render.view_valid)){
        draw_batch_default_geometry(s,b,planes,guard,mask,plan_checked);return;
    }
    int bias=split ? 0:stage_window_sign(run);
    unsigned count=split ? split:3u*(unsigned)abs(stage_window_run[run++]);
    while(!split && count<b->n_idx && stage_window_sign(run)==bias)
        count+=3u*(unsigned)abs(stage_window_run[run++]);
    if(count==b->n_idx){
        if(bias)stage_window_depth_state(b,bias);
        draw_batch_default_geometry(s,b,planes,guard,mask,plan_checked);
        if(bias)stage_window_depth_state(b,0);
        return;
    }
    StageIndexRuns visible={0};
    int planned=city_plan_runs(s,b,planes,mask,&visible);
    if(!planned && (mask || !stage_screen_runs(s,b,planes,&visible))){
        visible.count=1;visible.span[0]=(StageIndexSpan){0,b->n_idx};
        visible.live_spans=mask ? 1u:0u;
    }
    if(!visible.count)return;
    const JgsVert *v=stage_batch_vertices(s,b);
    const unsigned short *ix=stage_batch_indices(s,b);
    unsigned span=0,first=0,last=count;
    int applied=0;
    while(first<b->n_idx && span<visible.count){
        const StageIndexSpan *part=visible.span+span;
        unsigned start=first>part->first ? first:part->first;
        unsigned end=last<part->first+part->count ? last:part->first+part->count;
        if(start<end){
            if(split){
                int clamp=first==0;
                if(applied!=clamp){sceGuTexWrap(clamp ? GU_CLAMP:GU_REPEAT,GU_REPEAT);applied=clamp;}
            }else if(bias!=applied){stage_window_depth_state(b,bias);applied=bias;}
            if(mask && (visible.live_spans&(1u<<span)))
                draw_batch_clipped(s,b,planes,guard,mask,start,end);
            else {profile.fast_triangles+=(end-start)/3;draw_indexed(s,v,ix+start,end-start);}
        }
        if(part->first+part->count<=last)span++;
        if(last<=part->first+part->count){
            first=last;
            if(split)last=b->n_idx;
            else if(first<b->n_idx){
                bias=stage_window_sign(run);
                do {last+=3u*(unsigned)abs(stage_window_run[run++]);}
                while(last<b->n_idx && stage_window_sign(run)==bias);
            }
        }
    }
    if(applied){
        if(split)sceGuTexWrap(GU_REPEAT,GU_REPEAT);
        else stage_window_depth_state(b,0);
    }
}
static void draw_batch(Stage *s,const JgsBatch *batch,const float planes[6][4],const float guard[6][4],unsigned mask)
{
    if(ge_schedule_city_direct())mask=0;
    if(city_owner==s)geometry_probe_batch((unsigned)(batch-s->batch),mask);
    GPU_REPLAY_MATERIAL(REPLAY_MATERIAL_STAGE,s->base,(unsigned)(batch-s->batch),batch->tex,batch->flags);
    stage_city_hunt_visit(s,batch);
    GPU_TEXTURE_SCOPE(s,batch);
    CITY_SCOPE(s,CITY_GEOMETRY);
    draw_batch_geometry(s,batch,planes,guard,mask,0);
}

/* Invariant within each stage draw: keep palette/pixel uploads per texture,
   but emit filtering/format/wrap commands only once for the draw invocation. */
static void stage_texture_sampler(int wrap_u,int wrap_v)
{
    CITY_SCOPE(NULL,CITY_MATERIAL);
    sceGuClutMode(GU_PSM_8888,0,0xff,0);
    sceGuTexMode(GU_PSM_T8,0,0,1);
    sceGuTexFunc(GU_TFX_MODULATE,GU_TCC_RGBA);
    sceGuTexFilter(GU_LINEAR,GU_LINEAR);
    sceGuTexWrap(wrap_u,wrap_v);
    if(stage_mips.owner) {
        sceGuTexLevelMode(GU_TEXTURE_AUTO,0.f);
        stage_mips.grind_bias_set=0;
    }
}
static void stage_texture_state(void){stage_texture_sampler(GU_REPEAT,GU_REPEAT);}
static void bind_tex(Stage *s, int key)
{
    int t=(int)stage_sampler_texture(s,(unsigned)key);
    if(stage_sampler_owner==s)stage_sampler_apply((unsigned)key);
    CITY_SCOPE(s,CITY_MATERIAL);
    if(shibuya_window.owner==s && key==SHIBUYA_WINDOW_BINDING){
        stage_bind_shibuya_window(s);return;
    }
    unsigned area_page=stage_area_override(s,(unsigned)t);
    if(area_page==SHIBUYA_USE_CITY_158)t=158;
    else if(area_page){
        const StageShibuyaPages *region=stage_mips.shibuya;
        const StageTextureLayout *layout=&region->page[area_page-1].layout;
        const unsigned char *palette=region->image[area_page-1];
        const unsigned char *base=palette+layout->palette_bytes;
        unsigned format=layout->packed4,levels=stage_mipmaps_enabled ? layout->levels:0;
        sceGuTexMode(format==2 ? GU_PSM_8888:format==1 ? GU_PSM_T4:GU_PSM_T8,levels,0,1);
        sceGuTexFilter(levels ? GU_LINEAR_MIPMAP_NEAREST:GU_LINEAR,GU_LINEAR);
        if(layout->palette_bytes)sceGuClutLoad(layout->palette_bytes/32,palette);
        stage_palette_record_blocks(s,layout->palette_bytes/32);
        const unsigned char *lower=base+stage_texture_image_bytes(SHIBUYA_PAGE_WIDTH,SHIBUYA_PAGE_WIDTH,format);
        for(unsigned l=1;l<=levels;l++){
            unsigned width=SHIBUYA_PAGE_WIDTH>>l;
            ge_mip_image(l,width,width,stage_texture_stride(width,format),lower);
            lower+=stage_texture_image_bytes(width,width,format);
        }
        sceGuTexImage(0,SHIBUYA_PAGE_WIDTH,SHIBUYA_PAGE_WIDTH,stage_texture_stride(SHIBUYA_PAGE_WIDTH,format),base);
        texture_misses++;s->texswitch++;return;
    }
    JgsTex *tx = &s->tex[t];
    const unsigned char *cached=texture_owner==s && (unsigned)t<STAGE_TEXTURE_CACHE_SLOTS ? texture_pixels[t]:NULL;
    const unsigned char *clut=cached ? cached-texture_palette_bytes(s,(unsigned)t):texture_address(s,tx,tx->off_clut);
    unsigned blocks=stage_palette_count(s,(unsigned)t);
    stage_mip_state(s,(unsigned)t,&clut,&blocks);
    if(stage_water_texture(s,(unsigned)t)) {
        sceGuClutLoad(stage_palette_count(s,(unsigned)t),water_surface.data+64);
        stage_palette_record(s,(unsigned)t);
        sceGuTexImage(0,64,64,64,water_surface.data+1088+water_surface.frame*4096);
        s->texswitch++;return;
    }
    if(cached)texture_hits++;else texture_misses++;
    if(blocks)sceGuClutLoad(blocks,clut);
    stage_palette_record_blocks(s,blocks);
    sceGuTexImage(0,tx->w,tx->h,texture_stride(s,(unsigned)t),cached ? cached:texture_address(s,tx,tx->off_pix));
    s->texswitch++;
}

/* Changing only the addressing mode takes one GE word. Retain the image,
   palette and mip binding when adjacent batches share their texture. */
static void stage_bind_material(Stage *s,int key,int *current)
{
    if(*current==key)return;
    if(stage_sampler_only(s,*current,key))stage_sampler_apply((unsigned)key);
    else bind_tex(s,key);
    *current=key;
}

extern int stage_flat;
static void stage_begin_city_light(const Stage *s)
{
    city_light_active=(city_light_scale!=0xffffffu || city_light_lift) && stage_has_kogane_light(s);
    if(!city_light_active)return;
    /* Ambient material tracks the vertex colour and alpha. Each new or
       replayed list starts with the usual white diffuse texture material. */
#ifdef __PSP__
    sceGuDisable(GU_LIGHT0);sceGuColorMaterial(GU_AMBIENT);
    sceGuModelColor(city_light_lift,0xffffffffu,0,0);sceGuAmbient(0xff000000u|city_light_scale);
#endif
    sceGuEnable(GU_LIGHTING);city_batch_diffuse=0xffffff;city_batch_emission=city_light_lift;
}
static void stage_end_city_light(void)
{
    if(!city_light_active)return;
    sceGuDisable(GU_LIGHTING);city_light_active=0;
#ifdef __PSP__
    chars_ge_light_reset();
#endif
}
static void stage_batch_light(const Stage *s,const JgsBatch *b)
{
    if(!city_light_active)return;
    int diffuse=stage_kogane_diffuse(s,(unsigned)(b-s->batch));
    if(diffuse==city_batch_diffuse)return;
    if(diffuse<0)sceGuDisable(GU_LIGHTING);
    else {
        if(city_batch_diffuse<0)sceGuEnable(GU_LIGHTING);
        unsigned emission=city_light_lift;
        if(emission && diffuse!=0xffffff){
            emission=0;
            for(unsigned shift=0;shift<24;shift+=8){
                unsigned channel=((unsigned)diffuse>>shift)&255u,lift=(city_light_lift>>shift)&255u;
                emission|=((channel*lift+127u)/255u)<<shift;
            }
        }
        if(emission!=city_batch_emission){
#ifdef __PSP__
            sceGuSendCommandi(0x54,emission); /* GE material emission RGB */
#endif
            city_batch_emission=emission;
        }
    }
    city_batch_diffuse=diffuse;
}
static int draw_cached_material(Stage *s,const JgsBatch *b,int mask,int cullmode,int *tex,int *two,const float planes[6][4])
{
    stage_batch_light(s,b);
    if(stage_ranged_material(s,b))return 0;
    if(ge_schedule_city_direct())mask=0;
#if defined(__PSP__) || defined(JGR_TEST_STAGE_COMMANDS)
    unsigned index=(unsigned)(b-s->batch);
    if(command_cache_enabled<2 || !command_material_valid || cullmode || stage_flat || command_owner!=s || index>=command_count || !b->n_idx || stage_water_texture(s,b->tex))return 0;
    if(stage_gpu_texture_eligible(s,b))return 0;
    StageIndexRuns screen;
    int planned=city_plan_runs(s,b,planes,(unsigned)mask,&screen);
    int fallback=mask && !planned;
    /* Instanced props have their own local guard planes; their caller owns
       that fallback. Only the active city uses stage_prepared.guard. */
    if(fallback && !city_plan_active(s,planes))return 0;
    if(city_owner==s)geometry_probe_batch(index,fallback ? (unsigned)mask:0);
    GPU_REPLAY_MATERIAL(REPLAY_MATERIAL_STAGE,s->base,index,b->tex,b->flags);
    stage_city_hunt_visit(s,b);
    if(fallback || planned==2 || (planned ? screen.indices!=b->n_idx:stage_screen_runs(s,b,planes,&screen))) {
        if(!fallback && !screen.indices)return 1;
        {CITY_SCOPE(s,CITY_MATERIAL);
        int target=stage_tour_flat ? -2:stage_sampler_key(s,b);
        if(*tex!=target) {
            if(target==-2)sceGuDisable(GU_TEXTURE_2D);
            else {if(*tex==-2)sceGuEnable(GU_TEXTURE_2D);stage_bind_material(s,target,tex);}
            *tex=target;
        }
        if(*two!=1){sceGuDisable(GU_CULL_FACE);*two=1;}
        }
        if(fallback) {
            /* Material eligibility already fixed culling and texture state.
               Finish the ordinary draw here instead of repeating the same
               failed plan lookup through the caller's fallback path. */
            GPU_TEXTURE_SCOPE(s,b);
            CITY_SCOPE(s,CITY_GEOMETRY);
            draw_batch_geometry(s,b,planes,stage_prepared.guard,(unsigned)mask,1);return 1;
        }
        if(planned==2) {
            CITY_SCOPE(s,CITY_GEOMETRY);
            draw_city_partial(s,b,planes,stage_prepared.guard,(unsigned)mask,&screen);return 1;
        }
        profile.fast_triangles+=screen.indices/3;
        flush_index_runs(s,stage_batch_vertices(s,b),stage_batch_indices(s,b),&screen);return 1;
    }
    /* Prefix selection and the cached material+geometry call form one
       submission operation. Splitting this tiny path doubled timer reads
       without separating the GPU work encoded by the resident packet. */
    CITY_SCOPE(s,CITY_SUBMISSION);
    int target=stage_tour_flat ? -2:stage_sampler_key(s,b);
    unsigned offset=STAGE_COMMAND_PREFIX_WORDS;
    if(*tex!=target || *two!=1) {
        /* A mip material cannot fit the fixed prefix. Bind it
           normally, then reuse the unchanged cached geometry packet. */
        if(stage_tour_flat) {
            /* The original prefix enables texturing. Use its normal geometry
               suffix after selecting the same culling and the flat material. */
            if(*two!=1)sceGuDisable(GU_CULL_FACE);
            if(*tex!=-2)sceGuDisable(GU_TEXTURE_2D);
            *tex=-2;*two=1;
        } else if(*two==1 && stage_sampler_only(s,*tex,target)) {
            stage_sampler_apply((unsigned)target);*tex=target;
        } else if(target>=0 && stage_live_texture_bind(s,b->tex)) {
            sceGuDisable(GU_CULL_FACE);sceGuEnable(GU_TEXTURE_2D);
            bind_tex(s,target);*tex=target;*two=1;
        } else {
            offset=0;
            if(target!=-2) {
                stage_palette_record_blocks(s,stage_material_palette_count(s,target));
                if(stage_material_in_vram(s,target))texture_hits++;else texture_misses++;
                s->texswitch++;
            }
            *tex=target;*two=1;
        }
    }
    /* The caller publishes the current model before these packets. None
       of the stage's texture/clip paths changes it between submissions. */
    {CITY_SCOPE(s,CITY_SUBMISSION);ge_submit_call(command_packets[index]+offset);}
    s->drawn_tris+=b->n_idx/3;s->drawn_batches++;
    profile.fast_triangles+=b->n_idx/3;profile.draw_calls++;profile.cached_calls++;profile.material_calls++;return 1;
#else
    (void)s;(void)b;(void)mask;(void)cullmode;(void)tex;(void)two;(void)planes;return 0;
#endif
}

int stage_flat;   /* debug: draw untextured */
/* Perform the same object and optional tighter-batch decisions in a CPU-only
   pass. This lets many sphere tests share VFPU planes/register preservation.
   Larger banks retain the scalar path beyond these bounded stack arrays. */
static void prepare_visibility(const Stage *s,const float visible[6][4],const float guard[6][4],
                               signed char *objects,signed char *batches,int tight_boxes)
{
    unsigned started=0,spheres=0;
#if defined(__PSP__) && JGR_DIAGNOSTICS
    started=sceKernelGetSystemTimeLow();
#endif
    unsigned count=s->h->n_obj<STAGE_VISIBILITY_CACHE ? s->h->n_obj:STAGE_VISIBILITY_CACHE;
    unsigned source_count=count;
    const unsigned short *source=stage_source_objects(s,&source_count);
    const StageBox *boxes=tight_boxes ? stage_visibility_boxes(s):NULL;
    int defer=boxes && s->h->n_obj<=STAGE_VISIBILITY_CACHE;
    stage_prepared.visible_count=0;stage_prepared.visible_valid=s->h->n_obj<=STAGE_VISIBILITY_CACHE;
    prep_profile.source_candidates+=source_count;
    stage_frustum_begin(s,visible);
    ClipMathPlanes p;RenderMathState state;render_math_begin(&state);
    clip_math_prepare(&p,visible);clip_math_load(&p);
    for(unsigned at=0;at<source_count;at++) {
        unsigned i=source ? source[at]:at;
        const JgsObj *o=s->obj+i;
        int sky=s->sky_explicit ? (o->flags&JGS_O_SKY):o->r>=1500.f;
        if(sky || !stage_render_object(s,o)){objects[i]=-1;continue;}
        unsigned reused=stage_frustum_rejected(i,boxes!=NULL);
        if(reused) {
            objects[i]=-1;
            if(reused==2){profile.box_rejected++;prep_profile.early_rejected++;prep_profile.avoided_batches+=o->n_batch;}
            continue;
        }
        int distance=stage_distance_object_result(s,i,1);
        if(distance>0){objects[i]=-1;continue;}
        objects[i]=stage_frustum_object_sphere(i,&p,o,o->r) ? 0:-1;spheres++;
        if(objects[i]<0)continue;
        if(boxes && !stage_frustum_object_box(i,&p,boxes+i)) {
            objects[i]=-1;profile.box_rejected++;prep_profile.early_rejected++;
            prep_profile.avoided_batches+=o->n_batch;continue;
        }
        prep_profile.survivors++;
        if(stage_prepared.visible_valid) {
            if(stage_prepared.visible_count==STAGE_VISIBLE_OBJECTS) {
                stage_prepared.visible_valid=0;prep_profile.survivor_fallbacks++;
            } else stage_prepared.visible_objects[stage_prepared.visible_count++]=(unsigned short)i;
        }
        for(unsigned b=o->first_batch;b<o->first_batch+o->n_batch && b<stage_prepared.batch_capacity;b++) {
            /* A current-camera proof over the complete object also covers
               every contained batch. Crossings retain their individual
               tests; no old camera, LOD or occlusion result is reused. */
            if(distance>=0 && stage_distance_batch(s,i,b)){batches[b]=-1;continue;}
            batches[b]=0;
            if(s->batch_bounds && o->n_batch>1 && s->batch_bounds[b].r<o->r*.8f) {
                const StageBatchBound *q=s->batch_bounds+b;
                batches[b]=clip_math_sphere_visible(&p,q,q->r) ? 0:-1;spheres++;
            }
        }
    }
    clip_math_prepare(&p,guard);clip_math_load(&p);
    unsigned guard_count=stage_prepared.visible_valid ? stage_prepared.visible_count:count;
    for(unsigned at=0;at<guard_count;at++) {
        unsigned i=stage_prepared.visible_valid ? stage_prepared.visible_objects[at]:at;
        if(objects[i]<0)continue;
        const JgsObj *o=s->obj+i;
        objects[i]=(signed char)clip_math_sphere_mask(&p,o,o->r);spheres++;
        if(objects[i]<0)continue;
        for(unsigned b=o->first_batch;b<o->first_batch+o->n_batch && b<stage_prepared.batch_capacity;b++) {
            if(batches[b]<0)continue;
            batches[b]=objects[i];
            if(objects[i] && s->batch_bounds && o->n_batch>1 && s->batch_bounds[b].r<o->r*.8f) {
                const StageBatchBound *q=s->batch_bounds+b;
                if(defer)batches[b]|=STAGE_GUARD_PENDING;
                else {batches[b]=(signed char)clip_math_sphere_mask(&p,q,q->r);spheres++;}
            }
        }
    }
    render_math_end(&state);
#if defined(__PSP__) && JGR_DIAGNOSTICS
    started=sceKernelGetSystemTimeLow()-started;
#endif
    vfpu_profile_visibility(started,spheres);
}

/* Coarse object guards stay ahead of occluder selection. Detailed batch
   guards run only for surviving objects/batches; certified blocker batches
   and successful batch-occlusion candidates are resolved on demand above.
   Tightening afterward only removes clip planes, so it cannot invalidate a
   published blocker or change which objects occlusion hid this frame. */
static void stage_finish_guard_masks(const Stage *s)
{
    unsigned count=stage_prepared.visible_valid ? stage_prepared.visible_count:
        (s->h->n_obj<STAGE_VISIBILITY_CACHE ? s->h->n_obj:STAGE_VISIBILITY_CACHE);
    const StageBox *boxes=!stage_prepared.cullmode ? stage_visibility_boxes(s):NULL;
    ClipMathPlanes packed;RenderMathState state;int loaded=0;
    for(unsigned at=0;at<count;at++) {
        unsigned i=stage_prepared.visible_valid ? stage_prepared.visible_objects[at]:at;
        int old=stage_prepared.masks[i];if(old<0)continue;
        unsigned mask=(unsigned)old;
        if(mask && boxes)mask=stage_guard_box_inside(stage_prepared.guard,boxes[i].center,boxes[i].extent,mask);
        stage_prepared.masks[i]=(signed char)mask;
        unsigned cleared=(unsigned)old&~mask;const JgsObj *o=s->obj+i;
        for(unsigned b=o->first_batch;b<o->first_batch+o->n_batch && b<stage_prepared.batch_capacity;b++) {
            int bm=stage_batch_masks()[b];if(bm<0)continue;
            if(bm&STAGE_GUARD_PENDING) {
                if(!loaded){clip_math_prepare(&packed,stage_prepared.guard);render_math_begin(&state);clip_math_load(&packed);loaded=1;}
                bm=clip_math_sphere_mask(&packed,s->batch_bounds+b,s->batch_bounds[b].r);
            }
            if(bm>=0) {
                bm&=~cleared;
                if(bm && boxes && !(o->flags&JGS_O_INSTANCE) && visibility_batch_extents && b<visibility_batch_count) {
                    const StageBatchBound *bound=s->batch_bounds+b;
                    float center[3]={bound->cx,bound->cy,bound->cz};
                    bm=(int)stage_guard_box_inside(stage_prepared.guard,center,visibility_batch_extents[b],(unsigned)bm);
                }
            }
            stage_batch_masks()[b]=(signed char)bm;
        }
    }
    if(loaded)render_math_end(&state);
}
/* The expensive object preparation is independent of opaque/alpha pass.
   Cache only CPU values; the GE always sees a freshly published model. */
static const float stage_identity[16] __attribute__((aligned(16)))={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
static const StagePropPrepared *stage_prepare_prop_object(Stage *s,unsigned object,const float delta[16],
                                                        const float clip[16],StagePropPrepared *scratch)
{
    CITY_SCOPE(s,CITY_INSTANCE);
    StagePropDrawCache *cache=s->prop_draw_cache;StagePropPrepared *entry=scratch;
    if(cache) {
        if(!cache->clip_valid || memcmp(cache->clip,clip,64)) {
            memcpy(cache->clip,clip,64);cache->clip_valid=1;
            for(unsigned i=0;i<STAGE_PROP_DRAW_SLOTS;i++)cache->entry[i].valid=0;
        }
        entry=cache->entry+(object%STAGE_PROP_DRAW_SLOTS);
        if(entry->valid && entry->object==object && !memcmp(entry->delta,delta,64)) {
            profile.prop_prepare_hits++;return entry;
        }
    }
    profile.prop_prepared++;entry->valid=1;entry->object=object;memcpy(entry->delta,delta,64);
    const StageInstance *instance=stage_object_instance(s,object);
    float model[16],local_clip[16];
    if(instance) {
        for(unsigned r=0;r<4;r++)for(unsigned c=0;c<4;c++)
            model[r*4+c]=((delta[r*4]*instance->matrix[c]+delta[r*4+1]*instance->matrix[4+c])+delta[r*4+2]*instance->matrix[8+c])+(c==3 ? delta[r*4+3]:0.f);
    } else memcpy(model,delta,64);
    for(unsigned r=0;r<4;r++)for(unsigned c=0;c<4;c++) {
        float value=0;for(unsigned k=0;k<4;k++)value+=clip[r*4+k]*model[k*4+c];
        if(!isfinite(value) || !isfinite(model[r*4+c])){entry->mask=-1;return entry;}
        local_clip[r*4+c]=value;
        ((float *)&entry->model)[c*4+r]=model[r*4+c];
    }
    clip_planes(local_clip,entry->planes,entry->guard);
    const JgsObj *object_bound=s->obj+object;JgsObj local_bound={0};
    if(instance){memcpy(&local_bound.cx,&instance->bound.cx,16);object_bound=&local_bound;}
    entry->mask=sphere_clip_mask(entry->planes,object_bound)<0 ? -1:sphere_clip_mask(entry->guard,object_bound);
    return entry;
}
static void stage_draw_prepared_object(Stage *s,unsigned object,const StagePropPrepared *prepared,
                                      int pass,int cullmode,int standalone,int *texture,int *two_sided)
{
    const JgsObj *o=s->obj+object;int cur_tex=standalone ? -1:*texture,two=standalone ? -1:*two_sided;
    if(standalone) {
        CITY_SCOPE(s,CITY_MATERIAL);
        stage_texture_state();sceGuEnable(GU_DEPTH_TEST);sceGuDepthMask(GU_FALSE);
        if(!pass){sceGuDisable(GU_BLEND);sceGuDisable(GU_ALPHA_TEST);}
        else {sceGuEnable(GU_ALPHA_TEST);sceGuAlphaFunc(GU_GREATER,0x20,0xff);sceGuEnable(GU_BLEND);sceGuBlendFunc(GU_ADD,GU_SRC_ALPHA,GU_ONE_MINUS_SRC_ALPHA,0,0);}
    }
    if(standalone)sceGuEnable(GU_TEXTURE_2D);
    {CITY_SCOPE(s,CITY_SUBMISSION);
    if(standalone) {
        sceGumMatrixMode(GU_MODEL);sceGumPushMatrix();sceGumLoadMatrix(&prepared->model);
        /* Full cached packets assume the current model has been published. */
#if defined(__PSP__) || defined(JGR_TEST_STAGE_COMMANDS) || defined(JGR_TEST_GUM_MODEL)
        sceGumUpdateMatrix();
#endif
    } else {
        /* stage_draw owns a published, clean identity in GUM. Direct GE
           matrices avoid copying that identity through the GUM stack for
           every static instance; later GUM draws cannot overwrite them. */
        ge_submit_model(stage_object_instance(s,object)->matrix);
    }}
    int blend_dst=GU_ONE_MINUS_SRC_ALPHA;
    unsigned before=s->drawn_batches;
    for(unsigned bi=o->first_batch;bi<o->first_batch+o->n_batch;bi++) {
        const JgsBatch *b=s->batch+bi;if(stage_batch_alpha(s,b)!=pass || !b->n_idx)continue;
        if(!standalone && stage_tour_hidden(s,o,b))continue;
        if(pass)stage_blend_dst(stage_city_blend_dst(s,b),&blend_dst);
        STAGE_TOUR_SELECT(standalone ? 0u:stage_tour_material(s,o,b,pass));
        if(draw_cached_material(s,b,prepared->mask,cullmode,&cur_tex,&two,prepared->planes))continue;
        {CITY_SCOPE(s,CITY_MATERIAL);
        if((b->flags&JGS_B_NOTEX) || stage_flat || stage_tour_flat){if(cur_tex!=-2){sceGuDisable(GU_TEXTURE_2D);cur_tex=-2;}}
        else {if(cur_tex==-2)sceGuEnable(GU_TEXTURE_2D);stage_bind_material(s,stage_sampler_key(s,b),&cur_tex);}
        int target=(b->flags&JGS_B_2SIDED) || cullmode==0;
        if(two!=target){if(target)sceGuDisable(GU_CULL_FACE);else sceGuEnable(GU_CULL_FACE);two=target;}
        }
        draw_batch(s,b,prepared->planes,prepared->guard,(unsigned)prepared->mask);
    }
    stage_blend_dst(GU_ONE_MINUS_SRC_ALPHA,&blend_dst);
    if(s->drawn_batches!=before){s->drawn_obj++;if(stage_object_instance(s,object))profile.prop_instance_draws++;}
    {CITY_SCOPE(s,CITY_SUBMISSION);
    if(standalone) {
        sceGumPopMatrix();
#if defined(__PSP__) || defined(JGR_TEST_STAGE_COMMANDS) || defined(JGR_TEST_GUM_MODEL)
        sceGumUpdateMatrix();
#endif
    } else {
        ge_submit_model(stage_identity);
        *texture=cur_tex;*two_sided=two;
    }}
    if(standalone){sceGuDisable(GU_ALPHA_TEST);sceGuDisable(GU_BLEND);sceGuDisable(GU_TEXTURE_2D);sceGuEnable(GU_CULL_FACE);}
}
static void stage_draw_shared_object(Stage *s,unsigned object,const float clip[16],int mask,int pass,int cullmode,
                                     int *texture,int *two_sided)
{
    if(!(stage_object_pass_mask(s,object)&(1u<<pass))){profile.prop_empty_passes++;return;}
    StagePropPrepared scratch;const StagePropPrepared *prepared;
    if(!mask) {
        /* The world bound already proves every vertex lies inside the GE
           guard. No local planes or sphere test are needed. Keep this
           accepted object out of the clipping cache so it cannot
           evict a crossing object or be reused as prepared local planes. */
        scratch.mask=0;prepared=&scratch;
    } else prepared=stage_prepare_prop_object(s,object,stage_identity,clip,&scratch);
    if(prepared->mask>=0)stage_draw_prepared_object(s,object,prepared,pass,cullmode,0,texture,two_sided);
}
/* Keep original object order, including empty instance pass boundaries.
   Masks remain intact for batch rejection, actor queries and frame capture.
   Large/debug banks retain the full scan, including its uncached tail. */
static void stage_prepare_visible_list(const Stage *s)
{
    unsigned input_count=stage_prepared.visible_valid ? stage_prepared.visible_count:s->h->n_obj;
    int compact=stage_prepared.visible_valid;
    stage_prepared.visible_count=stage_prepared.visible_valid=0;
    if(!visible_list_enabled || s->h->n_obj>STAGE_VISIBILITY_CACHE)return;
    unsigned count=0;
    for(unsigned at=0;at<input_count;at++) {
        unsigned i=compact ? stage_prepared.visible_objects[at]:at;
        if(stage_prepared.masks[i]<0)continue;
        if(count==STAGE_VISIBLE_OBJECTS)return;
        stage_prepared.visible_objects[count++]=(unsigned short)i;
    }
    stage_prepared.visible_count=count;stage_prepared.visible_valid=1;
    profile.city_list_objects+=count;
}
static const unsigned short *stage_visible_objects(const Stage *s,const signed char *visibility,unsigned *count)
{
    *count=s->h->n_obj;
    if(!visible_list_enabled || !stage_prepared.ready || !stage_prepared.visible_valid ||
       stage_prepared.owner!=s || stage_prepared.base!=s->base || visibility!=stage_prepared.masks)return NULL;
    *count=stage_prepared.visible_count;return stage_prepared.visible_objects;
}
#ifdef JGR_STAGE_GROUPING
#include "stage_order.inc"
static void draw_pass_scan(Stage *s,const float visible[6][4],const float planes[6][4],const float guard[6][4],const float clip[16],int cullmode,int alpha_pass,signed char *visibility,const signed char *batch_visibility)
{
    StageOrder order={.tex=-1,.two=-1,.clip=clip};unsigned depth_bias=0;int blend_dst=GU_ONE_MINUS_SRC_ALPHA;
    int refined=!cullmode && stage_visibility_boxes(s)!=NULL;
    int grouping=texture_grouping_enabled && !alpha_pass && !stage_flat && s->batch_bounds;
#if JGR_GRIND_TEXTURE_TOUR
    /* The experimental disjoint-material queue has no placement ownership.
       Keep the production's source order in both arms of this test. */
    grouping=0;
#endif
    if(grouping) {
        order.radius_x=sqrtf(clip[0]*clip[0]+clip[1]*clip[1]+clip[2]*clip[2]);
        order.radius_y=sqrtf(clip[4]*clip[4]+clip[5]*clip[5]+clip[6]*clip[6]);
        order.radius_w=sqrtf(clip[12]*clip[12]+clip[13]*clip[13]+clip[14]*clip[14]);
    }
    /* Each pass has a fresh software texture cache, so give it a matching GU
       state too.  The opaque pass can finish on a JGS_B_NOTEX batch and leave
       GU_TEXTURE_2D disabled.  Without this reset the alpha pass still binds
       textures, but the GE draws their vertex colours only; which object is
       last changes with frustum culling, causing textured stairs to turn white
       when the camera moves by a few degrees. */
    sceGuEnable(GU_TEXTURE_2D);
    unsigned object_count;const unsigned short *objects=stage_visible_objects(s,visibility,&object_count);
    profile.city_object_visits+=object_count;
    for (unsigned at = 0; at < object_count; at++) {
        unsigned i=objects ? objects[at]:at;
        JgsObj *o = &s->obj[i];
        int mask;
        if(i<STAGE_VISIBILITY_CACHE)mask=visibility[i];
        else {
            /* City backgrounds use the original citysky banks; omit only
               baked duplicates, not large architecture. */
            int sky=s->sky_explicit ? (o->flags & JGS_O_SKY) : o->r>=1500.f;
            mask=sky || !stage_render_object(s,o) || stage_distance_object(s,i) || sphere_clip_mask(visible,o)<0 ? -1:sphere_clip_mask(guard,o);
            if(i<STAGE_VISIBILITY_CACHE)visibility[i]=(signed char)mask;
        }
        if (mask<0) continue;
        if(stage_tour_hidden(s,o,NULL) || !savings_probe_city_draw(!!(o->flags&JGS_O_FAR),alpha_pass))continue;
        if(o->flags&JGS_O_INSTANCE) {
            flush_order(s,&order,planes,guard,cullmode);stage_decal_end(depth_bias);depth_bias=0;stage_blend_dst(GU_ONE_MINUS_SRC_ALPHA,&blend_dst);
            stage_draw_shared_object(s,i,clip,mask,alpha_pass,cullmode,&order.tex,&order.two);continue;
        }
        if(visible_list_enabled && s->object_passes && !(s->object_passes[i]&(4u<<alpha_pass))) {
            profile.city_empty_passes++;continue;
        }
        int counted = 0;
        for (unsigned b = o->first_batch; b < o->first_batch + o->n_batch; b++) {
            JgsBatch *bt = &s->batch[b];
            if (stage_batch_alpha(s,bt) != alpha_pass) continue;
            if(stage_tour_hidden(s,o,bt) || !savings_probe_far_texture(!!(o->flags&JGS_O_FAR),bt->flags&JGS_B_NOTEX ? -1:bt->tex))continue;
            if((i>=STAGE_VISIBILITY_CACHE || b>=stage_prepared.batch_capacity) && stage_distance_batch(s,i,b))continue;
            if(i<STAGE_VISIBILITY_CACHE && b<stage_prepared.batch_capacity && batch_visibility[b]<0){profile.rejected_batches++;continue;}
            int batch_mask=mask;
            if(refined && i<STAGE_VISIBILITY_CACHE && b<stage_prepared.batch_capacity)batch_mask=batch_visibility[b];
            if(s->batch_bounds && o->n_batch>1 && s->batch_bounds[b].r<o->r*.8f) {
                profile.tested_batches++;
                if(i<STAGE_VISIBILITY_CACHE && b<stage_prepared.batch_capacity)batch_mask=batch_visibility[b];
                else {
                    if(batch_clip_mask(visible,s->batch_bounds+b)<0){profile.rejected_batches++;continue;}
                    if(mask)batch_mask=batch_clip_mask(guard,s->batch_bounds+b);
                }
                if(batch_mask<0){profile.rejected_batches++;continue;}
            }
            if (!counted) { s->drawn_obj++; counted = 1; }
            if(alpha_pass){stage_decal_apply(s,bt,&depth_bias);stage_blend_dst(stage_city_blend_dst(s,bt),&blend_dst);}
            if(grouping && !batch_mask && !(bt->flags&JGS_B_NOTEX) && !stage_ranged_material(s,bt)) {
                const StageBatchBound *bound=s->batch_bounds+b;StageOrderEntry entry={.batch=bt,.bound=bound,.mask=0};
                if(isfinite(bound->cx) && isfinite(bound->cz) && fabsf(bound->cx)<1e8f && fabsf(bound->cz)<1e8f) {
                    int x=(int)floorf(bound->cx/512.f),z=(int)floorf(bound->cz/512.f);
                    if(order.count==STAGE_ORDER_WINDOW || (order.count && (order.cell_x!=x || order.cell_z!=z)))flush_order(s,&order,planes,guard,cullmode);
                    order.cell_x=x;order.cell_z=z;order.entry[order.count++]=entry;continue;
                }
            }
            int batch_cull=depth_bias==STAGE_ROOF_DEPTH_BIAS ? 2:cullmode;
            STAGE_TOUR_SELECT(stage_tour_material(s,o,bt,alpha_pass));
            if(!grouping && draw_cached_material(s,bt,batch_mask,batch_cull,&order.tex,&order.two,planes))continue;
            flush_order(s,&order,planes,guard,cullmode);
            ordered_draw(s,&order,bt,(unsigned)batch_mask,planes,guard,batch_cull);
        }
    }
    flush_order(s,&order,planes,guard,cullmode);
    stage_decal_end(depth_bias);stage_blend_dst(GU_ONE_MINUS_SRC_ALPHA,&blend_dst);
}

#else
static void draw_pass_scan(Stage *s,const float visible[6][4],const float planes[6][4],const float guard[6][4],const float clip[16],int cullmode,int alpha_pass,signed char *visibility,const signed char *batch_visibility)
{
    (void)clip;int cur_tex = -1, cur_2s = -1;unsigned depth_bias=0;int blend_dst=GU_ONE_MINUS_SRC_ALPHA;
    int refined=!cullmode && stage_visibility_boxes(s)!=NULL;
    /* Each pass has a fresh software texture cache, so give it a matching GU
       state too.  The opaque pass can finish on a JGS_B_NOTEX batch and leave
       GU_TEXTURE_2D disabled.  Without this reset the alpha pass still binds
       textures, but the GE draws their vertex colours only; which object is
       last changes with frustum culling, causing textured stairs to turn white
       when the camera moves by a few degrees. */
    sceGuEnable(GU_TEXTURE_2D);
    unsigned object_count;const unsigned short *objects=stage_visible_objects(s,visibility,&object_count);
    profile.city_object_visits+=object_count;
    for (unsigned at = 0; at < object_count; at++) {
        unsigned i=objects ? objects[at]:at;
        JgsObj *o = &s->obj[i];
        int mask;
        if(i<STAGE_VISIBILITY_CACHE)mask=visibility[i];
        else {
            /* City backgrounds use the original citysky banks; omit only
               baked duplicates, not large architecture. */
            int sky=s->sky_explicit ? (o->flags & JGS_O_SKY) : o->r>=1500.f;
            mask=sky || !stage_render_object(s,o) || stage_distance_object(s,i) || sphere_clip_mask(visible,o)<0 ? -1:sphere_clip_mask(guard,o);
            if(i<STAGE_VISIBILITY_CACHE)visibility[i]=(signed char)mask;
        }
        if (mask<0) continue;
        if(stage_tour_hidden(s,o,NULL) || !savings_probe_city_draw(!!(o->flags&JGS_O_FAR),alpha_pass))continue;
        STAGE_GEOMETRY_SCOPE(s,o->flags&JGS_O_FAR);
        if(o->flags&JGS_O_INSTANCE) {
            stage_decal_end(depth_bias);depth_bias=0;stage_blend_dst(GU_ONE_MINUS_SRC_ALPHA,&blend_dst);
            stage_draw_shared_object(s,i,clip,mask,alpha_pass,cullmode,&cur_tex,&cur_2s);continue;
        }
        if(visible_list_enabled && s->object_passes && !(s->object_passes[i]&(4u<<alpha_pass))) {
            profile.city_empty_passes++;continue;
        }
        int counted = 0;
        for (unsigned b = o->first_batch; b < o->first_batch + o->n_batch; b++) {
            JgsBatch *bt = &s->batch[b];
            if (stage_batch_alpha(s,bt) != alpha_pass) continue;
            if(stage_tour_hidden(s,o,bt) || !savings_probe_far_texture(!!(o->flags&JGS_O_FAR),bt->flags&JGS_B_NOTEX ? -1:bt->tex))continue;
            if((i>=STAGE_VISIBILITY_CACHE || b>=stage_prepared.batch_capacity) && stage_distance_batch(s,i,b))continue;
            if(i<STAGE_VISIBILITY_CACHE && b<stage_prepared.batch_capacity && batch_visibility[b]<0){profile.rejected_batches++;continue;}
            int batch_mask=mask;
            if(refined && i<STAGE_VISIBILITY_CACHE && b<stage_prepared.batch_capacity)batch_mask=batch_visibility[b];
            if(s->batch_bounds && o->n_batch>1 && s->batch_bounds[b].r<o->r*.8f) {
                profile.tested_batches++;
                if(i<STAGE_VISIBILITY_CACHE && b<stage_prepared.batch_capacity)batch_mask=batch_visibility[b];
                else {
                    if(batch_clip_mask(visible,s->batch_bounds+b)<0){profile.rejected_batches++;continue;}
                    if(mask)batch_mask=batch_clip_mask(guard,s->batch_bounds+b);
                }
                if(batch_mask<0){profile.rejected_batches++;continue;}
            }
            if (!counted) { s->drawn_obj++; counted = 1; }
            if(alpha_pass){stage_decal_apply(s,bt,&depth_bias);stage_blend_dst(stage_city_blend_dst(s,bt),&blend_dst);}
            int batch_cull=depth_bias==STAGE_ROOF_DEPTH_BIAS ? 2:cullmode;
            STAGE_TOUR_SELECT(stage_tour_material(s,o,bt,alpha_pass));
            if(draw_cached_material(s,bt,batch_mask,batch_cull,&cur_tex,&cur_2s,planes))continue;
            {CITY_SCOPE(s,CITY_MATERIAL);
            if ((bt->flags & JGS_B_NOTEX) || stage_flat || stage_tour_flat) { if (cur_tex != -2) { sceGuDisable(GU_TEXTURE_2D); cur_tex = -2; } }
            else { if (cur_tex == -2) sceGuEnable(GU_TEXTURE_2D); stage_bind_material(s,stage_sampler_key(s,bt),&cur_tex); }
            int two = (bt->flags & JGS_B_2SIDED) || batch_cull == 0;
            if (two != cur_2s) {
                if (two) sceGuDisable(GU_CULL_FACE); else sceGuEnable(GU_CULL_FACE);
                cur_2s = two;
            }
            }
            draw_batch(s,bt,planes,guard,(unsigned)batch_mask);
        }
    }
    stage_decal_end(depth_bias);stage_blend_dst(GU_ONE_MINUS_SRC_ALPHA,&blend_dst);
}

#endif

#include "stage_command_chain.inc"
#include "stage_far_batch.inc"
#include "stage_draw_list.inc"
#include "stage_material_order.inc"

#include "grind_light_depth.h"
static void draw_light_indices(Stage *s,const JgsBatch *bt,const float planes[6][4],
                               const float guard[6][4],unsigned mask,unsigned first,unsigned end)
{
    if(first==end)return;
    if(mask)draw_batch_clipped(s,bt,planes,guard,mask,first,end);
    else {
        profile.fast_triangles+=(end-first)/3;
        draw_indexed(s,stage_batch_vertices(s,bt),stage_batch_indices(s,bt)+first,end-first);
    }
}
static void draw_grind_light(Stage *s,const JgsBatch *bt,const GrindLightDepth *depth,
                             const float planes[6][4],const float guard[6][4],unsigned mask)
{
    GPU_REPLAY_MATERIAL(REPLAY_MATERIAL_STAGE,s->base,(unsigned)(bt-s->batch),bt->tex,bt->flags);
    GPU_TEXTURE_SCOPE(s,bt);
    unsigned start=0;
    for(unsigned i=0;i<2 && depth->spans[i].end;i++) {
        unsigned first=3u*depth->spans[i].first,end=3u*depth->spans[i].end;
        draw_light_indices(s,bt,planes,guard,mask,start,first);
        sceGuDepthOffset(depth->bias);
        draw_light_indices(s,bt,planes,guard,mask,first,end);
        sceGuDepthOffset(0);
        start=end;
    }
    draw_light_indices(s,bt,planes,guard,mask,start,bt->n_idx);
}

static void draw_prepared_light(Stage *s,const JgsBatch *bt,const GrindLightJob *job,unsigned batch)
{
    GPU_REPLAY_MATERIAL(REPLAY_MATERIAL_STAGE,s->base,batch,bt->tex,bt->flags);
    GPU_TEXTURE_SCOPE(s,bt);
    unsigned first=job->batches[batch].first_run,end=first+job->batches[batch].run_count;
    unsigned bias=0;
    for(unsigned i=first;i<end;i++){
        const GrindLightRun *run=job->runs+i;
        if(bias!=run->bias){bias=run->bias;sceGuDepthOffset(bias);}
        if(run->expanded){
            ge_submit_gum(GU_TRIANGLES,VFMT&~GU_INDEX_16BIT,run->count,NULL,job->vertices+run->first);
            s->drawn_tris+=run->count/3;s->drawn_batches++;profile.draw_calls++;
            profile.clipped_vertices+=run->count;
        }else{
            draw_indexed(s,stage_batch_vertices(s,bt),stage_batch_indices(s,bt)+run->first,run->count);
            profile.fast_triangles+=run->count/3;
        }
    }
    if(bias)sceGuDepthOffset(0);
}

/* Menu banks retain the direct path. Placed world props need the same
   near/guard clipping as city geometry when the camera reaches their bed,
   rails or walls. A world-space sphere test alone cannot protect the GE. */
enum { DRAW_MENU_OBJECT, DRAW_PLACED_OBJECT, DRAW_PARKED_BASE, DRAW_PARKED_BODY };
static void draw_object_shared(Stage *s,int idx,const float *clip,int uvtex,float u,float v,int selected_pass,StageObjectBatch *batch,int placed)
{
    if (!s->base || idx < 0 || idx >= (int)s->h->n_obj) return;
    JgsObj *o=&s->obj[idx];if(!o->n_batch)return;
    unsigned first=o->first_batch,end=first+o->n_batch,stride=1;
    /* The intact 08a9 model exports its anchored root first, the moving
       child body next and the anchored sibling last, at both detail levels. */
    if(placed==DRAW_PARKED_BODY) {
        if(o->n_batch<=2)return;
        first++;end--;
    } else if(placed==DRAW_PARKED_BASE && o->n_batch>2)stride=o->n_batch-1;
    if(placed && grind_light_owner==s && clip && stage_light_beyond_draw_depth(o,idx,clip))return;
    /* The upper mask retains zero-index material batches and both possible
       tex59 passes before Kogane's source override binds. If the optional
       load-time cache is unavailable, retain the original two-pass scan. */
    unsigned passes=s->object_passes ? (s->object_passes[idx]>>2)&3u:3u;
    float local_planes[6][4],local_guard[6][4];
    float (*planes)[4]=batch?batch->planes:local_planes,(*guard)[4]=batch?batch->guard:local_guard;int mask=0;
    const GrindLightJob *lights=placed ? grind_light_job:NULL;
    if(lights){
        if(lights->stage!=s || (unsigned)idx>=sizeof lights->ready/sizeof lights->ready[0] ||
           !lights->ready[idx] || lights->object_mask[idx]<0)return;
    }else if(clip){
        if(!batch || !batch->clip_valid || memcmp(batch->clip,clip,sizeof batch->clip)) {
            clip_planes(clip,planes,guard);
            if(batch){memcpy(batch->clip,clip,sizeof batch->clip);batch->clip_valid=1;}
        }
        if(sphere_clip_mask(planes,s->obj+idx)<0)return;
        mask=sphere_clip_mask(guard,s->obj+idx);if(mask<0)return;
    }
    if(batch) {
        if(batch->uv && uvtex<0)sceGuTexOffset(0.f,0.f);
        /* A placement can reuse the bound image with a different scroll
           selection. Update its sampler even if no image bind follows. */
        if(placed && batch->texture>=0 && batch->uv!=uvtex+1)
            sceGuTexWrap(batch->texture==uvtex ? GU_REPEAT:GU_CLAMP,GU_CLAMP);
        batch->uv=uvtex+1;
    }
    int cur_tex=batch ? batch->texture:-1,textured=batch ? batch->textured:1;
    if(!batch || !batch->started) {
        if(placed)stage_texture_sampler(GU_CLAMP,GU_CLAMP);else stage_texture_state();
        sceGuDisable(GU_CULL_FACE);sceGuEnable(GU_TEXTURE_2D);sceGuEnable(GU_DEPTH_TEST);
        sceGuDepthMask(GU_FALSE);
        if(batch)batch->started=1;
    }
    int blend_dst=GU_ONE_MINUS_SRC_ALPHA;
    for (int pass = 0; pass < 2; pass++) {
        if(selected_pass>=0 && pass!=selected_pass)continue;
        if(!(passes&(1u<<pass)))continue;
        /* Direct draws reset texture state between passes. The explicit
           batch instead retains the real binding and enable state, including
           an untextured final strip, across both passes and placements. */
        if(!batch){cur_tex=-1;textured=1;sceGuEnable(GU_TEXTURE_2D);}
        if(!batch || batch->pass!=pass) {
            if (pass == 0) { sceGuDisable(GU_BLEND); sceGuDisable(GU_ALPHA_TEST); sceGuDepthMask(GU_FALSE); }
            else { sceGuEnable(GU_ALPHA_TEST); sceGuAlphaFunc(GU_GREATER, 0x20, 0xff); sceGuEnable(GU_BLEND); sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0); }
            if(batch)batch->pass=pass;
        }
        for (unsigned b=first;b<end;b+=stride) {
            JgsBatch *bt = &s->batch[b];
            if (stage_batch_alpha(s,bt) != pass) continue;
            /* Placed objects: per-batch view/guard masks like the city pass, so
               only the batches that cross a guard plane are clipped. */
            int batch_mask=mask;
            if(lights){
                if(lights->batch_mask[b]<0)continue;
            }else if(clip && mask && s->batch_bounds && o->n_batch>1) {
                if(batch_clip_mask(planes,s->batch_bounds+b)<0){profile.rejected_batches++;continue;}
                batch_mask=batch_clip_mask(guard,s->batch_bounds+b);if(batch_mask<0){profile.rejected_batches++;continue;}
            }
            if (bt->flags & JGS_B_NOTEX) { if (textured) { sceGuDisable(GU_TEXTURE_2D); textured = 0; } }
            else {
                if(!textured){sceGuEnable(GU_TEXTURE_2D);textured=1;}
                int key=stage_sampler_key(s,bt);
                if(key!=cur_tex) {
                    stage_bind_material(s,key,&cur_tex);
                    if(placed && uvtex>=0)sceGuTexWrap(bt->tex==uvtex ? GU_REPEAT:GU_CLAMP,GU_CLAMP);
                }
            }
            if(uvtex>=0)sceGuTexOffset(bt->tex==uvtex ? u:0.f,bt->tex==uvtex ? v:0.f);
            /* The two-sided, vertex-coloured light on the Benten and Grind
               set objects uses source-alpha plus destination at both LODs. */
            int add_light=placed && pass && bt->flags==(JGS_B_ALPHA|JGS_B_2SIDED|JGS_B_NOTEX) &&
                          bt->n_vert==40 && bt->n_idx==108;
            if(pass)stage_blend_dst(add_light ? GU_FIX:stage_city_blend_dst(s,bt),&blend_dst);
            if(lights)draw_prepared_light(s,bt,lights,b);
            else if(placed && grind_light_owner==s && grind_light_depth[b].bias)
                draw_grind_light(s,bt,grind_light_depth+b,planes,guard,(unsigned)batch_mask);
            else if(clip)draw_batch(s,bt,planes,guard,(unsigned)batch_mask);
            else ge_submit_gum(GU_TRIANGLES, VFMT, bt->n_idx, stage_batch_indices(s,bt), stage_batch_vertices(s,bt));
        }
    }
    stage_blend_dst(GU_ONE_MINUS_SRC_ALPHA,&blend_dst);
    if(batch){batch->texture=cur_tex;batch->textured=textured;return;}
    /* An empty alpha pass used to leave these defaults behind. Preserve
       them for subsequent draws without its enable/disable churn. */
    if(!(passes&2u) && (selected_pass<0 || selected_pass==1)) {
        sceGuAlphaFunc(GU_GREATER,0x20,0xff);
        sceGuBlendFunc(GU_ADD,GU_SRC_ALPHA,GU_ONE_MINUS_SRC_ALPHA,0,0);
    }
    if(uvtex>=0)sceGuTexOffset(0.f,0.f);
    stage_end_taxi_sampler(s);
    sceGuDisable(GU_ALPHA_TEST); sceGuDisable(GU_BLEND); sceGuDisable(GU_TEXTURE_2D); sceGuEnable(GU_CULL_FACE);
}
static void draw_object(Stage *s,int idx,const float *clip,int uvtex,float u,float v,int selected_pass)
{draw_object_shared(s,idx,clip,uvtex,u,v,selected_pass,NULL,0);}
void stage_draw_obj(Stage *s,int idx){draw_object(s,idx,NULL,-1,0,0,-1);}
void stage_draw_obj_clipped(Stage *s,int idx,const float clip[16]){draw_object(s,idx,clip,-1,0,0,-1);}
void stage_draw_obj_uv_clipped(Stage *s,int idx,const float clip[16],int tex,float u,float v)
{draw_object(s,idx,clip,tex,u,v,-1);}
void stage_object_batch_begin(StageObjectBatch *batch,Stage *s)
{*batch=(StageObjectBatch){.stage=s,.texture=-1,.textured=1,.pass=-1};}
void stage_object_batch_draw(StageObjectBatch *batch,int idx,const float clip[16])
{if(batch && batch->stage)draw_object_shared(batch->stage,idx,clip,-1,0,0,-1,batch,0);}
void stage_object_batch_draw_uv(StageObjectBatch *batch,int idx,const float clip[16],int tex,float u,float v)
{if(batch && batch->stage)draw_object_shared(batch->stage,idx,clip,tex,u,v,-1,batch,0);}
void stage_draw_placed_object(Stage *s,StageObjectBatch *batch,int idx,const float clip[16],
                              int scrolling_texture,float scroll_v)
{
    draw_object_shared(s,idx,clip,scrolling_texture,0.f,scroll_v,-1,batch,DRAW_PLACED_OBJECT);
}
void stage_draw_parked_part(Stage *s,StageObjectBatch *batch,int idx,const float clip[16],int body)
{
    draw_object_shared(s,idx,clip,-1,0.f,0.f,-1,batch,body ? DRAW_PARKED_BODY:DRAW_PARKED_BASE);
}
void stage_object_batch_end(StageObjectBatch *batch)
{
    if(!batch)return;
    if(batch->uv)sceGuTexOffset(0.f,0.f);
    if(batch->started) {
        stage_end_taxi_sampler(batch->stage);
        /* Match the direct path's final defaults even if no alpha material
           was present. Preserve per-object alpha order inside the scope. */
        if(batch->pass!=1) {
            sceGuAlphaFunc(GU_GREATER,0x20,0xff);
            sceGuBlendFunc(GU_ADD,GU_SRC_ALPHA,GU_ONE_MINUS_SRC_ALPHA,0,0);
        }
        sceGuDisable(GU_ALPHA_TEST);sceGuDisable(GU_BLEND);sceGuDisable(GU_TEXTURE_2D);sceGuEnable(GU_CULL_FACE);
    }
    *batch=(StageObjectBatch){0};
}

int stage_prop_visible(Stage *s,int handle,const float position[3],const float eye[3],
                       const float forward[3],float tangent)
{
    const StageRenderRecord *record=stage_prop_record(s,handle);
    if(!record || !position || !eye || !forward)return 0;
    for(unsigned k=0;k<3;k++)if(!isfinite(position[k]))return 0;
    StagePropDrawCache *cache=s->prop_draw_cache;ObjectView scratch,*view=&scratch;
    if(cache) {
        float key[7];memcpy(key,eye,12);memcpy(key+3,forward,12);key[6]=tangent;
        if(!cache->view_valid || memcmp(key,cache->view_key,sizeof key)) {
            memcpy(cache->view_key,key,sizeof key);cache->view_valid=1;
            object_view_setup(&cache->view,source_render.h->stage,eye,forward,tangent,1.f);
        }
        view=&cache->view;
    } else object_view_setup(view,source_render.h->stage,eye,forward,tangent,1.f);
    if(record->kind==10){
        scratch=*view;view=&scratch;
        view->cx=eye[0]+view->fx*source_render.center[0];
        view->cz=eye[2]+view->fz*source_render.center[0];
        view->radius2=source_render.radius[0]*source_render.radius[0];
    }
    return object_pickup_visible(view,position[0],position[1],position[2]);
}
static int stage_draw_prop_range(Stage *s,int handle,unsigned part,const float delta[16],const float position[3],
                                const float eye[3],const float forward[3],float tangent,const float clip[16],int pass)
{
    const StageRenderRecord *r=stage_prop_record(s,handle);
    if(!r || !source_render.prop_hidden[handle-1] || !delta || !position || !eye || !forward || !clip || (unsigned)pass>1)return 0;
    if(part!=~0u && part>=r->near_count)return 0;
    for(unsigned k=0;k<16;k++)if(!isfinite(delta[k]) || !isfinite(clip[k]))return 0;
    if(!savings_probe_city_record(r->kind))return 0;
    if(!stage_prop_visible(s,handle,position,eye,forward,tangent))return 0;
    float dx=position[0]-eye[0],dy=position[1]-eye[1],dz=position[2]-eye[2];
    float distance=(dx*dx+dy*dy)+dz*dz;
    int far=source_lod && r->lod2>0.f && distance>=stage_render_lod2(s,r,distance);
    /* Kogane's animated sign has a single rigid far root, with no child.
       Its root pass owns that far mesh; the child pass must emit nothing. */
    if(far && part!=~0u && part!=0)return 0;
    unsigned first=far ? r->far_first:r->near_first+(part==~0u ? 0:part);
    unsigned count=far ? r->far_count:part==~0u ? r->near_count:1;
    unsigned submitted=s->drawn_batches;int began=0;
    for(unsigned i=first;i<first+count;i++) {
        if(!(stage_object_pass_mask(s,i)&(1u<<pass))){profile.prop_empty_passes++;continue;}
        StagePropPrepared scratch;const StagePropPrepared *prepared=stage_prepare_prop_object(s,i,delta,clip,&scratch);
        if(prepared->mask<0)continue;
        if(!began){stage_begin_city_light(s);began=1;}
        stage_draw_prepared_object(s,i,prepared,pass,0,1,NULL,NULL);
    }
    if(began)stage_end_city_light();
    return (int)(s->drawn_batches-submitted);
}
int stage_draw_prop(Stage *s,int handle,const float delta[16],const float position[3],
                    const float eye[3],const float forward[3],float tangent,const float clip[16],int pass)
{return stage_draw_prop_range(s,handle,~0u,delta,position,eye,forward,tangent,clip,pass);}
int stage_draw_prop_part(Stage *s,int handle,unsigned part,const float delta[16],const float position[3],
                         const float eye[3],const float forward[3],float tangent,const float clip[16],int pass)
{return stage_draw_prop_range(s,handle,part,delta,position,eye,forward,tangent,clip,pass);}

static unsigned stage_prepare_settings(void)
{
    unsigned flags=(!!stage_flat)|((!!visibility_enabled)<<1)|((!!geometry_occlusion)<<2)|
        ((!!plane_occlusion)<<3)|((!!visible_list_enabled)<<4)|((!!source_sectors)<<5)|
        ((!!source_lod)<<6)|((!!source_ranges)<<7)|((!!material_order_enabled)<<8);
#ifdef JGR_STAGE_GROUPING
    flags|=(!!texture_grouping_enabled)<<9;
#endif
    return flags;
}
static int stage_prepared_inputs(const Stage *s,const float visible[6][4],const float clip[16],int cullmode)
{
    return s && s->base && visible && clip &&
        stage_prepared.owner==s && stage_prepared.base==s->base && stage_prepared.cullmode==cullmode &&
        !memcmp(stage_prepared.visible,visible,sizeof stage_prepared.visible) &&
        !memcmp(stage_prepared.clip,clip,sizeof stage_prepared.clip);
}
static int stage_prepared_matches(const Stage *s,const float visible[6][4],const float clip[16],int cullmode)
{return stage_prepared.ready && stage_prepared.pending && stage_prepared_inputs(s,visible,clip,cullmode);}
void stage_prepare_draw(Stage *s,const float visible[6][4],const float clip[16],int cullmode)
{
#if JGR_VIEW_DIAGNOSTIC
    /* A pending list may survive an omitted city draw. Rebuild when a
       source-record filter changes, even with an identical held camera. */
    static unsigned previous_record_filter;
    unsigned active=view_probe_mode();
    unsigned filter=active==VIEW_NO_BUILDINGS || active==VIEW_NO_STREET_PROPS ? active : VIEW_NORMAL;
    if(filter!=previous_record_filter){stage_prepared_forget();previous_record_filter=filter;}
#endif
#if JGR_SAVINGS_PROBE
    static unsigned probe_mode;
    unsigned mode=savings_probe_mode();
    if(mode!=probe_mode){stage_prepared_forget();probe_mode=mode;}
#endif
    if(stage_prepared_matches(s,visible,clip,cullmode))return;
    if(s && s->base && s->h && visible && clip)prepare_reuse_work[0]++;
    if(prepare_reuse_enabled && stage_prepared.retained && !stage_prepared.pending &&
       stage_prepared.settings==stage_prepare_settings() &&
       stage_prepared_inputs(s,visible,clip,cullmode)) {
        stage_capture_forget();stage_prepared.ready=stage_prepared.pending=stage_prepared.reused=1;
        prepare_reuse_work[1]++;
        prepare_reuse_work[4]+=stage_prepared.visible_count;
        prepare_reuse_work[5]+=stage_prepared.draw_count[0]+stage_prepared.draw_count[1];
        return;
    }
    stage_capture_forget();
    stage_prepared_forget();
    if(!s || !s->base || !s->h || !visible || !clip)return;
    prepare_reuse_work[2]++;
    prep_profile.frames++;
    stage_prepared.owner=s;stage_prepared.base=s->base;stage_prepared.cullmode=cullmode;
    stage_prepared.previous_special=source_render.previous_special;
    stage_prepared.settings=stage_prepare_settings();
    stage_prepared.reused=0;
    stage_prepared.pending=stage_prepared.building=1;
    memcpy(stage_prepared.visible,visible,sizeof stage_prepared.visible);
    memcpy(stage_prepared.clip,clip,sizeof stage_prepared.clip);
    stage_distance_prepare(s,clip);
    clip_planes(clip,stage_prepared.planes,stage_prepared.guard);
    clip_math_prepare(&city_screen_packed,stage_prepared.planes);
    clip_math_prepare(&city_guard_packed,stage_prepared.guard);city_planes_ready=1;
    {CITY_SCOPE(s,CITY_SOURCE);stage_render_prepare(s);}
    /* Unused and source-rejected entries are explicitly invalid, including
       batches beyond a culled object. A published blocker must be submitted. */
    stage_reset_masks(s);
    {CITY_SCOPE(s,CITY_FRUSTUM);prepare_visibility(s,visible,stage_prepared.guard,stage_prepared.masks,stage_batch_masks(),cullmode==0);}
    if(cullmode==0){CITY_SCOPE(s,CITY_OCCLUSION);stage_visibility_apply_detail(s,visible,clip,stage_prepared.masks,stage_object_mask_capacity(&stage_prepared),
        stage_batch_masks(),stage_prepared.batch_capacity,
        stage_prepared.visible_valid ? stage_prepared.visible_objects:NULL,stage_prepared.visible_count,stage_visibility_boxes(s)!=NULL);}
    /* Final guard refinement also compacts survivors and assembles ordered
       draw entries. Its fused work is included in the frustum scope. */
    {CITY_SCOPE(s,CITY_FRUSTUM);stage_finish_preparation(s);}
    stage_material_order_prepare(s);
    stage_prepared.building=0;stage_prepared.ready=1;
    /* Leaving Shibuya's special volume expands selection for ONE draw.
       That transition must run again with ordinary coverage next frame. */
    stage_prepared.retained=prepare_reuse_enabled && source_render.owner==s &&
        source_render.view_valid && stage_prepared.previous_special==source_render.special;
}

#include "stage_city_submission.inc"
#include "stage_replay.inc"
/* Placed scenery draws after the city. Only rely on its blockers when
   the complete ordinary opaque pass was submitted from this camera. */
int stage_placed_occluders(const Stage *s,const float clip[16])
{
    if(!stage_actor_occluders(s) || !clip || stage_prepared.pending || !s->drawn_tris ||
       memcmp(clip,stage_prepared.clip,sizeof stage_prepared.clip) ||
       view_probe_mode()!=VIEW_NORMAL || savings_probe_mode()!=SAVINGS_NORMAL)return 0;
#if JGR_GRIND_TOUR
    if(grind_tour_filter==GRIND_TOUR_NO_GLASS || grind_tour_filter==GRIND_TOUR_NO_WINDOWS ||
       grind_tour_filter==GRIND_TOUR_NO_FAR)return 0;
#endif
#if JGR_WORKLOAD_PROBE
    if(ge_schedule_workload()==WORKLOAD_NO_CITY)return 0;
#endif
#if JGR_CITY_SUBMISSION
    if(city_submission.owner==s && city_submission.mode==ISO_CITY_BYPASS)return 0;
#endif
    return 1;
}
#if JGR_GRIND_VIEW_TRIALS
static unsigned late_sky_frames;
unsigned stage_late_sky_frames(void){return late_sky_frames;}
int stage_can_draw_late_sky(const Stage *s)
{
    /* A reused view can replay a single list containing opaque AND alpha
       geometry. Leave its sky in the normal early pass. */
    return stage_prepared.owner==s && stage_prepared.ready && stage_prepared.pending && !stage_prepared.reused;
}
void stage_draw(Stage *s,const float visible[6][4],const float clip[16],int cullmode)
{stage_draw_with_sky(s,visible,clip,cullmode,NULL,NULL);}
void stage_draw_with_sky(Stage *s,const float visible[6][4],const float clip[16],int cullmode,
                         void (*draw_sky)(void *),void *sky_view)
#else
void stage_draw(Stage *s,const float visible[6][4],const float clip[16],int cullmode)
#endif
{
    int saved_flat=stage_flat;
    if(savings_probe_mode()==SAVINGS_CITY_FLAT)stage_flat=1;
    stage_prepare_draw(s,visible,clip,cullmode);
    if(!stage_prepared_matches(s,visible,clip,cullmode)){stage_flat=saved_flat;return;}
    unsigned mode=view_probe_mode();
    if(view_mode_hides(mode,VIEW_NO_CITY)) {
        /* Keep the same visibility result for the actors and next frame.
           An unconsumed preparation would force a full city rebuild on
           every held-camera trial frame and charge that to hiding draws. */
        stage_prepared.pending=0;
        s->drawn_obj=s->drawn_tris=s->drawn_batches=s->texswitch=0;
        stage_flat=saved_flat;
        return;
    }
    /* Publish the preceding sky, then release city work in bounded groups.
       This amortizes flushes without holding the entire city until later
       CPU draw/next-frame player work. No GE wait or draw reordering. */
    {CITY_SCOPE(s,CITY_SUBMISSION);ge_writeback_city_append_begin();}
    stage_city_hunt_draw_begin(s);
    /* Consume once: source_render_prepare's transition coverage belongs to
       this draw, while certified actor cones stay valid until frame end. */
    stage_prepared.pending=0;
    int bypass=stage_city_submit_begin(s);
    signed char *visibility=stage_prepared.masks,*batch_visibility=stage_batch_masks();
    const float (*planes)[4]=stage_prepared.planes,(*guard)[4]=stage_prepared.guard;
    fragment_index_bytes=0;
    stage_texture_state();
    if(stage_mips.owner==s && stage_mips.shibuya)
        sceGuTexLevelMode(GU_TEXTURE_AUTO,savings_probe_city_mip_bias(GRIND_MIP_BIAS));
#if JGR_GRIND_LOD_TRIALS
    /* Set the sampler outside the replayable draw list so a cache hit
       and a newly submitted list use the same mip selection. */
    float mip_bias=stage_mips.owner==s && stage_mips.count ? savings_probe_city_mip_bias(0.f):0.f;
    if(mip_bias)sceGuTexLevelMode(GU_TEXTURE_AUTO,mip_bias);
#endif
    s->drawn_obj = s->drawn_tris = s->drawn_batches = s->texswitch = 0;
#if JGR_FPS_LOGGING
    stage_geometry_far=0;
#endif
    if(city_owner==s)city_draw_completed=1;
    sceGumMatrixMode(GU_MODEL); sceGumLoadIdentity();
#if defined(__PSP__) || defined(JGR_TEST_STAGE_COMMANDS) || defined(JGR_TEST_GUM_MODEL)
    sceGumUpdateMatrix();
#endif
    sceGuEnable(GU_TEXTURE_2D);
    sceGuFrontFace(cullmode == 2 ? GU_CCW : GU_CW);
    sceGuEnable(GU_DEPTH_TEST); sceGuDepthMask(GU_FALSE);
    stage_begin_city_light(s);
    StageReplayCapture replay=stage_replay_begin(s,bypass);
    if(!replay.hit) {
    /* opaque */
    sceGuDisable(GU_BLEND); sceGuDisable(GU_ALPHA_TEST);
    if(!bypass && !view_mode_hides(mode,VIEW_NO_CITY_OPAQUE))draw_pass(s,visible,planes,guard,clip,cullmode,0,visibility,batch_visibility);
#if JGR_GRIND_VIEW_TRIALS
    if(draw_sky) {
        draw_sky(sky_view);late_sky_frames++;
        stage_texture_state();sceGuEnable(GU_TEXTURE_2D);
        sceGuFrontFace(cullmode==2 ? GU_CCW:GU_CW);
    }
#endif
    /* alpha: punch-through test + blend, no depth write */
    sceGuEnable(GU_ALPHA_TEST); sceGuAlphaFunc(GU_GREATER, 0x20, 0xff);
    sceGuEnable(GU_BLEND); sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
    if(!bypass && !view_mode_hides(mode,VIEW_NO_CITY_ALPHA))draw_pass(s,visible,planes,guard,clip,cullmode,1,visibility,batch_visibility);
    stage_replay_end(s,&replay);
    }
    stage_city_submit_end(s);
    stage_end_city_light();
#if JGR_FPS_LOGGING
    stage_geometry_report(s);
#endif
    stage_city_hunt_draw_end();
    STAGE_TOUR_SELECT(0);
    sceGuDisable(GU_ALPHA_TEST); sceGuDisable(GU_BLEND);
    sceGuEnable(GU_CULL_FACE);
    sceGuDisable(GU_TEXTURE_2D);
    /* Replayed lists can also leave the city sampler active. */
    if(stage_mips.owner==s && (stage_mips.grind_bank || stage_mips.shibuya)) {
        sceGuTexLevelMode(GU_TEXTURE_AUTO,0.f);
        stage_mips.grind_bias_set=0;
    }
#if JGR_GRIND_LOD_TRIALS
    if(mip_bias)sceGuTexLevelMode(GU_TEXTURE_AUTO,0.f);
#endif
    {CITY_SCOPE(s,CITY_SUBMISSION);ge_writeback_city_end();}
    stage_flat=saved_flat;
}

void stage_free(Stage *s) {gfx_wait_idle();forget_textures(s);release_stage_data(s);}

#include "stage_frame_dump.inc"

void stage_draw_sky(Stage *s)
{
    if (!s->base) return;
    int cur_tex = -1,blend_dst=GU_ONE_MINUS_SRC_ALPHA;
    stage_texture_state();
    sceGuDisable(GU_CULL_FACE); sceGuEnable(GU_TEXTURE_2D); sceGuDisable(GU_DEPTH_TEST); sceGuDepthMask(GU_TRUE);
    for (int pass = 0; pass < 2; pass++) {
        if (pass == 0) { sceGuDisable(GU_BLEND); sceGuDisable(GU_ALPHA_TEST); }
        else { sceGuEnable(GU_BLEND); sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0); }
        for (unsigned i = 0; i < s->h->n_obj; i++) {
            JgsObj *o = &s->obj[i]; if (o->r < 1500.f) continue;
            for (unsigned b = o->first_batch; b < o->first_batch + o->n_batch; b++) {
                JgsBatch *bt = &s->batch[b];
                if (stage_batch_alpha(s,bt) != pass) continue;
                if (bt->flags & JGS_B_FALLBACK) continue;   /* unresolved sky slot: leave the stage back colour instead */
                if(pass)stage_blend_dst(stage_city_blend_dst(s,bt),&blend_dst);
                int key=bt->flags&JGS_B_NOTEX ? bt->tex:stage_sampler_key(s,bt);stage_bind_material(s,key,&cur_tex);
                ge_submit_gum(GU_TRIANGLES, VFMT, bt->n_idx, stage_batch_indices(s,bt), stage_batch_vertices(s,bt));
            }
        }
    }
    stage_blend_dst(GU_ONE_MINUS_SRC_ALPHA,&blend_dst);
    sceGuDisable(GU_BLEND); sceGuEnable(GU_DEPTH_TEST); sceGuDepthMask(GU_FALSE); sceGuEnable(GU_CULL_FACE);
}
