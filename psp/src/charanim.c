#include "game_trace.h"
#include "diagnostics.h"
#include "gfx.h"
#include "ge_projection.h"
#include "garage_render_list.h"
#include "kogane_window_mesh.h"
#include <pspkernel.h>
#include <pspgu.h>
#include <pspgum.h>
#include <malloc.h>
#include <string.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "charanim_scope.h"
#include "model_texture_mips.h"
#include "grind_texture_lod.h"
#include "grind_render.h"
#include "fps_render_detail.h"
#include "asset_progress.h"
#ifdef JGR_CHAR_ALLOC_LIMIT
static int char_limit_active;
static void *char_limited_alloc(size_t alignment,size_t bytes)
{return char_limit_active && bytes>JGR_CHAR_ALLOC_LIMIT ? NULL:memalign(alignment,bytes);}
#define memalign char_limited_alloc
#endif
static float hud_reciprocal_scale=1.f,hud_depth_shift;
static int fade_active;
static unsigned fade_colour;
static void (*shadow_receiver)(int);
void chars_shadow_receiver(void (*hook)(int)){shadow_receiver=hook;}
static void (*shadow_bounds)(const float [2][3]);
void chars_shadow_bounds(void (*hook)(const float [2][3])){shadow_bounds=hook;}
static void shadow_opaque_mode(int bounded)
{
    if(shadow_receiver)shadow_receiver(bounded && shadow_bounds ? CHAR_SHADOW_BOUNDED:CHAR_SHADOW_UNBOUNDED);
}
void chars_hud_depth(float scale,float shift){hud_reciprocal_scale=scale;hud_depth_shift=shift;}
#include "charpose.h"
#include "pose_sample.h"
#include "source_light.h"
#include "skyclip.h"
#include "citysky.h"
#include "ge_submit.h"
#include "rival_probe.h"
static const float (*background_planes)[4];
static const float (*material_planes)[4];
static const float (*batch_planes)[4];
void chars_batch_frustum(const float planes[6][4]){batch_planes=planes;}
static const Chars *final_floor_bank;
static float final_floor_view[6][4],final_floor_guard[6][4];
static ClipMathPlanes final_floor_packed;
static unsigned char final_floor_codes[CHAR_CPU_SKIN_VERTICES];
static CharFinalClipProfile final_clip_profile;
#ifdef __PSP__
typedef char final_clip_budget[(sizeof final_floor_bank+sizeof final_floor_view+
    sizeof final_floor_guard+sizeof final_floor_packed+sizeof final_floor_codes+
    sizeof final_clip_profile<=CHAR_FINAL_CLIP_BYTES) ? 1:-1];
#endif
void chars_final_clip_profile(CharFinalClipProfile *out)
{*out=final_clip_profile;memset(&final_clip_profile,0,sizeof final_clip_profile);}
void chars_final_floor_clip(const Chars *bank,const float clip[16])
{
    final_floor_bank=NULL;
    if(!bank || !clip)return;
    for(unsigned i=0;i<16;i++)if(!isfinite(clip[i]))return;
    /* Same NDC +/-4 guard as the static city. Keep actual near/far
       planes, and clip unsafe triangles back to the actual view. */
    for(unsigned p=0;p<6;p++) {
        float vn=0.f,gn=0.f,scale=p<4 ? .25f:1.f,sign=(p&1) ? -1.f:1.f;
        for(unsigned j=0;j<4;j++) {
            float v=clip[12+j]+sign*clip[(p/2)*4+j];
            float g=clip[12+j]+sign*scale*clip[(p/2)*4+j];
            final_floor_view[p][j]=v;final_floor_guard[p][j]=g;
            if(j<3){vn+=v*v;gn+=g*g;}
        }
        if(!(vn>0.f) || !(gn>0.f) || !isfinite(vn) || !isfinite(gn))return;
        vn=sqrtf(vn);gn=sqrtf(gn);
        for(unsigned j=0;j<4;j++){final_floor_view[p][j]/=vn;final_floor_guard[p][j]/=gn;}
    }
    clip_math_prepare(&final_floor_packed,final_floor_guard);final_floor_bank=bank;
}
static const float *material_sort_forward;
void chars_material_depth_sort(const float forward[3]){material_sort_forward=forward;}
static int material_selective;
static unsigned material_hidden_meshes;
static unsigned material_clip_mask=63;
#ifndef CHAR_GE_SKINNING
#ifdef __PSP__
#define CHAR_GE_SKINNING 1
#else
#define CHAR_GE_SKINNING 0
#endif
#endif
#ifndef JGR_FINAL_VERTEX_ADMISSION_RETRY
#ifdef __PSP__
#define JGR_FINAL_VERTEX_ADMISSION_RETRY 1
#else
#define JGR_FINAL_VERTEX_ADMISSION_RETRY 0
#endif
#endif
#if CHAR_GE_SKINNING && JGR_FINAL_VERTEX_ADMISSION_RETRY
static int final_vertex_admission_retry_enabled=1;
void chars_final_admission_retry_mode(int enabled){final_vertex_admission_retry_enabled=!!enabled;}
#else
void chars_final_admission_retry_mode(int enabled){(void)enabled;}
#endif
static unsigned ge_skin_batches,ge_skin_vertices,cpu_skin_batches,cpu_skin_vertices;
static int player_mesh_enabled=1,player_mesh_scope;
static const void *grind_body_actor;
static unsigned player_mesh_work[4];
void chars_player_mesh_mode(int enabled){player_mesh_enabled=!!enabled;}
void chars_player_mesh_scope(int active){player_mesh_scope=!!active;}
static float (*player_mesh_bounds)[3];
void chars_player_mesh_capture_bounds(float box[2][3])
{
    player_mesh_bounds=box;
    if(box){box[0][0]=INFINITY;box[1][0]=-INFINITY;}
}
void chars_player_mesh_totals(unsigned out[4]){memcpy(out,player_mesh_work,sizeof player_mesh_work);}
/* Cumulative unweighted submissions augment caller-scoped actor work;
   the legacy GE-vs-CPU skin profile keeps its original categorization. */
static unsigned ped_shared_skin_draws,ped_shared_skin_vertices;
typedef struct {
    const Chars *bank;
    const JgcBatch *batch;
    void *vertices;
    unsigned short bones[8];
    /* nbones is bounded by CHAR_RENDER_MAX_BONES on every render path.
       Preserve the full byte used by the cel packet's cut counter. */
    unsigned nbones:13,count:8,flags:11;
    unsigned short page,pages; /* zero pages: transient live-list storage */
    union {
        const unsigned short *indices;
        const void *tint_source;
        const void *light_actor;
    };
    union {
        unsigned end; /* exclusive source batch index, zero for one batch */
        unsigned light_frame;
    };
    unsigned short nvert,nidx;
    unsigned short source_nvert,source_nidx;
} GePacket;
enum { GE_PACKET_PED=1,GE_PACKET_STRIP=2,GE_PACKET_NATIVE=4,GE_PACKET_FINAL=8,GE_PACKET_FINAL_UNLIT=16,GE_PACKET_FINAL_NORMAL=32,GE_PACKET_FINAL_CEL=64,GE_PACKET_ACTOR_INDICES=128,GE_PACKET_RUNS=256,GE_PACKET_TINT=512,GE_PACKET_GRIND_BODY=1024 };
static CharFinalVertexProfile final_vertex_profile;
static int final_vertex_enabled=1;
void chars_final_vertex_mode(int enabled){final_vertex_enabled=!!enabled;}
void chars_final_vertex_profile(CharFinalVertexProfile *out)
{*out=final_vertex_profile;memset(&final_vertex_profile,0,sizeof final_vertex_profile);}
#ifdef __PSP__
/* The original packet was 36 bytes; group metadata has a fixed list offset. */
typedef char group_metadata_budget[(sizeof(GePacket)<=52) ? 1:-1];
#endif
static GePacket ge_packets[512];
static int ge_packets_active;
#if CHAR_GE_SKINNING
static unsigned char ge_packet_memory[CHAR_GE_PACKET_BYTES] __attribute__((aligned(64)));
#define GE_PACKET_PAGES (CHAR_GE_PACKET_BYTES/256)
/* Independent pins preserve every submitted address even if its hash-table
   entry is replaced by a collision later in the same asynchronous list. */
static unsigned char ge_packet_pinned[GE_PACKET_PAGES];
/* Page -> hash slot + 1. Old tags may survive a hash collision; validate
   the slot's CURRENT range before evicting it. This avoids scanning every
   cache entry whenever a small actor packet needs a few pages. */
static unsigned short ge_packet_owner[GE_PACKET_PAGES];
static unsigned ge_packet_cursor;
/* The frame, by packet_frame, in which a draw last held each page. */
static unsigned short ge_packet_used[GE_PACKET_PAGES],packet_frame;
/* The shortest run each step of packet_idle_steps could not give in this
   frame; no longer run is asked of that step again. Pins only grow within
   a frame, and what a taken run sets free is found by the next frame. */
static unsigned short packet_idle_refused[3];
typedef char packet_pages_in_fours[(GE_PACKET_PAGES%4u)==0 ? 1:-1];
#define FINAL_VERTEX_SEARCH_STEPS (GE_PACKET_PAGES*4u)
static unsigned final_vertex_search_budget;
/* Owner tags from evicted hash slots can remain until a page is reused. */
static GePacket *packet_page_owner(unsigned page)
{
    unsigned tag=ge_packet_owner[page];
    if(!tag)return NULL;
    GePacket *p=ge_packets+tag-1;
    return p->bank && p->pages && p->page<=page && page<p->page+p->pages ? p:NULL;
}
static GePacket *packet_reclaim_cpu(GePacket *p)
{
    if(p->bank && (p->flags&GE_PACKET_FINAL)) {
        if(p->count)final_vertex_profile.evictions++;
        p->bank=NULL;
    }
    return p;
}
/* Final's CPU results and GE packets share metadata as well as pages.
   Allocation addresses changed their collision pattern after unrelated
   structure edits. Keep adjacent batch IDs distributed deterministically;
   full bank/batch/context comparisons still decide every cache hit. */
static unsigned final_packet_hash(const Chars *c,const JgcBatch *b)
{return (unsigned)(b-c->batch)*73u+c->h->n_batches*19u+c->h->n_bones*37u;}
/* Prepared Final banks use 64 sets of eight ways within the same 512
   entries. Other callers retain their existing four-way layout. */
static GePacket *packet_slot_type(const Chars *c,const JgcBatch *b,unsigned nbones,int grouped,int compact,unsigned type)
{
    if(!ge_packets_active)return NULL;
    size_t key;unsigned ways;
    if(c->indexed_prepare){key=final_packet_hash(c,b);ways=8;}
    else {key=((size_t)c>>4)^((size_t)b>>4);key^=key>>9;key^=grouped ? 0x6d:0;key^=compact ? 0x39:0;ways=4;}
    if(type)key^=type==GE_PACKET_TINT ? 0xa9:0x57;
    if(type==GE_PACKET_GRIND_BODY)key^=(uintptr_t)grind_body_actor>>4;
    GePacket *set=ge_packets+((key&(512u/ways-1u))*ways),*victim=NULL;
    for(unsigned i=0;i<ways;i++) {
        GePacket *p=set+i;
        if(!(p->flags&GE_PACKET_FINAL) && (p->flags&(GE_PACKET_ACTOR_INDICES|GE_PACKET_TINT|GE_PACKET_GRIND_BODY))==type && p->bank==c && p->batch==b && p->nbones==nbones && (type==GE_PACKET_GRIND_BODY ? p->light_actor==grind_body_actor:!!p->end==grouped) && !!(p->flags&GE_PACKET_PED)==compact)return p;
        if(!p->bank)victim=p;
    }
    if(victim || type==GE_PACKET_TINT)return victim;
    for(unsigned i=0;i<ways;i++)if(!set[i].pages || !ge_packet_pinned[set[i].page])return packet_reclaim_cpu(set+i);
    /* Even if all ways are live, independent page pins protect their data. */
    return packet_reclaim_cpu(set);
}
static GePacket *packet_slot(const Chars *c,const JgcBatch *b,unsigned nbones,int grouped,int compact)
{return packet_slot_type(c,b,nbones,grouped,compact,0);}
/* The pool is a ring: a new packet takes the next run of pages that no draw
   of this frame holds, and the packets living there are lost. By that rule
   alone the pages of a figure behind the camera go as readily as those of a
   bank that left the scene long ago, and the figure is built again in the
   frame that brings it back into view. So a run of pages nobody has drawn
   from for a while is looked for first. The steps are 20 seconds, 4 seconds
   and two thirds of a second at 30 frames a second; the last step is the
   old rule, the pins alone. */
static const unsigned short packet_idle_steps[4]={600,120,20,0};
static void packet_pages_frame(void)
{
    /* Before the pins of the frame before are cleared: its pages were drawn
       from. Four pages at a time, since most of the pool is not in a frame
       and a packet's pages are pinned together. */
    packet_frame++;
    unsigned both=packet_frame|(unsigned)packet_frame<<16;
    for(unsigned i=0;i<GE_PACKET_PAGES;i+=4) {
        unsigned four;memcpy(&four,ge_packet_pinned+i,sizeof four);
        if(!four)continue;
        if(four==0x01010101u){memcpy(ge_packet_used+i,&both,sizeof both);memcpy(ge_packet_used+i+2,&both,sizeof both);continue;}
        for(unsigned j=i;j<i+4;j++)if(ge_packet_pinned[j])ge_packet_used[j]=packet_frame;
    }
    memset(packet_idle_refused,0xff,sizeof packet_idle_refused);
}
static void *packet_memory(unsigned bytes,unsigned *page,unsigned *pages,GePacket *owner)
{
    *pages=0;
    unsigned needed=(bytes+255)/256;
    if(!ge_packets_active || needed>GE_PACKET_PAGES)return NULL;
    for(unsigned step=0;step<4;step++) {
        unsigned idle=packet_idle_steps[step];
        if(idle && needed>=packet_idle_refused[step])continue;
        for(int pass=0;pass<2;pass++) {
            unsigned run=0;
            for(unsigned i=pass ? 0:ge_packet_cursor;i<GE_PACKET_PAGES;i++) {
                if(ge_packet_pinned[i]){run=0;continue;}
                if(idle && (unsigned short)(packet_frame-ge_packet_used[i])<idle) {
                    /* Drawn from lately. A page whose packet is gone is free all the same. */
                    const GePacket *recent=packet_page_owner(i);
                    if(recent){run=0;i=recent->page+recent->pages-1u;continue;}
                }
                if(++run<needed)continue;
                unsigned first=i+1-needed;
                for(unsigned j=first;j<=i;j++) {
                    GePacket *p=packet_page_owner(j);
                    if(p) {
                        if((p->flags&GE_PACKET_FINAL) && p->count)final_vertex_profile.evictions++;
                        p->bank=NULL;
                    }
                    ge_packet_owner[j]=(unsigned short)(owner-ge_packets+1);
                }
                memset(ge_packet_pinned+first,1,needed);
                ge_packet_cursor=(i+1)%GE_PACKET_PAGES;
                *page=first;*pages=needed;return ge_packet_memory+first*256;
            }
        }
        if(idle)packet_idle_refused[step]=(unsigned short)needed;
    }
    return NULL; /* All available ranges are still owned by this frame. */
}
#endif
static void final_indexed_reset(void);
static void chars_final_ge_normal_frame_begin(void);
static void final_cel_packet_frame_begin(void);
#include "char_me_pipeline.inc"
static void forget_preparation(const Chars *c);
static void preparation_begin(void);
static void forget_draw_plans(const Chars *c);
static void forget_arrows(const Chars *c);
static void forget_soul(const Chars *c);
static void forget_material_cache(const Chars *c);
static void forget_prop_me(const Chars *c);
static void forget_grind_me(const Chars *c);
static void grind_me_frame_fenced(void);
static void material_cache_frame_end(void);
static void forget_ped_shared(const Chars *c);
static void forget_traffic_locals(const Chars *c);
static void ped_me_drain(void);
static void actor_me_drain(void);
static void load_ped_native(Chars *c,const char *path);
static void forget_packets(const Chars *c)
{
    if(me_visual.active)visual_fence();
    forget_grind_me(c);forget_prop_me(c);
    actor_me_drain();
    forget_preparation(c);forget_arrows(c);forget_soul(c);forget_draw_plans(c);forget_material_cache(c);forget_ped_shared(c);forget_traffic_locals(c);
    for(unsigned i=0;i<512;i++)if(ge_packets[i].bank==c)ge_packets[i].bank=NULL;
}
static const float (*world_planes)[4];
static unsigned packet_prepared,packet_reused,packet_vertices,actors_culled;
static unsigned pose_us,packet_us,cpu_skin_us,bounds_us,posed_bones;
static unsigned posed_total_us,ge_skin_us,draw_skin_us; /* garage/actor draw phases */
static unsigned cel_cut_triangles,cel_batches;
static unsigned cel_mixed_batches,cel_mixed_saved_draws,cel_mixed_extra_bytes,cel_mixed_frame_bytes;
static unsigned cel_shared_cut_triangles;
/* Detailed actor clocks are diagnostic. Keep integer work counters and
   frame/section timing available without a timer syscall at every stage. */
#ifndef JGR_ACTOR_TIMING_FORCE
#define JGR_ACTOR_TIMING_FORCE 0
#endif
#if JGR_ACTOR_TIMING_FORCE
static unsigned final_cache_lookup_us;
#endif
unsigned chars_final_lookup_profile(void)
{
#if JGR_ACTOR_TIMING_FORCE
    unsigned value=final_cache_lookup_us;final_cache_lookup_us=0;return value;
#else
    return 0;
#endif
}
static int actor_timing_enabled;
void chars_actor_timing_mode(int enabled){actor_timing_enabled=JGR_DIAGNOSTICS && !!(enabled||JGR_ACTOR_TIMING_FORCE);}
int chars_actor_timing_enabled(void){return actor_timing_enabled;}
static unsigned render_clock(void)
{
#if defined(__PSP__) && JGR_DIAGNOSTICS
    return actor_timing_enabled ? sceKernelGetSystemTimeLow():0;
#else
    return 0;
#endif
}
#include "char_draw_plan.inc"
static int ped_packet_enabled=1,ped_packet_scope;
static CharPedOcclusionQuery ped_occlusion_query;
static void *ped_occlusion_context;
static unsigned ped_occlusion_tested,ped_occlusion_hidden;
void chars_ped_occlusion_profile(unsigned out[2])
{out[0]=ped_occlusion_tested;out[1]=ped_occlusion_hidden;ped_occlusion_tested=ped_occlusion_hidden=0;}
void chars_ped_occlusion_query(CharPedOcclusionQuery query,void *context)
{ped_occlusion_query=query;ped_occlusion_context=query ? context:NULL;}
static int ped_transform_mode,ped_transform_active;
static const float ped_identity[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
void chars_ped_transform_mode(int mode){ped_transform_mode=mode>=0 && mode<=2 ? mode:0;}
static CharPedPacketProfile ped_packet_window,ped_packet_total;
void chars_ped_packet_mode(int enabled){ped_packet_enabled=!!enabled;}
void chars_ped_packet_totals(CharPedPacketProfile *out){*out=ped_packet_total;}
void chars_ped_packet_profile(CharPedPacketProfile *out)
{*out=ped_packet_window;ped_packet_window=(CharPedPacketProfile){0};}
#define PED_PACKET_ADD(field,n) do {unsigned amount=(n);ped_packet_window.field+=amount;ped_packet_total.field+=amount;} while(0)
static int ped_me_record(Chars *,int,float,float,float,float,int,float,float,const float *,float);
static unsigned char_clut_blocks(const Chars *,unsigned);
static unsigned image_clut_blocks(const unsigned char *,unsigned);
#include "char_lod.inc"
#include "grind_ad_mips.inc"
void chars_cpu_profile(unsigned out[5])
{
    out[0]=pose_us;out[1]=packet_us;out[2]=cpu_skin_us;out[3]=bounds_us;out[4]=posed_bones;
    pose_us=packet_us=cpu_skin_us=bounds_us=posed_bones=0;
}
void chars_draw_phase_profile(unsigned out[3])
{out[0]=posed_total_us;out[1]=ge_skin_us;out[2]=draw_skin_us;posed_total_us=ge_skin_us=draw_skin_us=0;}
void chars_cel_profile(unsigned out[2])
{out[0]=cel_cut_triangles;out[1]=cel_batches;cel_cut_triangles=cel_batches=0;}
void chars_cel_mixed_profile(unsigned out[3])
{out[0]=cel_mixed_batches;out[1]=cel_mixed_saved_draws;out[2]=cel_mixed_extra_bytes;
 cel_mixed_batches=cel_mixed_saved_draws=cel_mixed_extra_bytes=0;}
void chars_cel_shared_profile(unsigned out[3])
{out[0]=cel_shared_cut_triangles;out[1]=cel_shared_cut_triangles*5u;out[2]=cel_shared_cut_triangles*2u;
 cel_shared_cut_triangles=0;}
static unsigned render_frame_serial;
unsigned chars_frame_serial(void){return render_frame_serial;}
void chars_forget_list_packets(void)
{
    /* Final and Grind keep mesh classifications in zero-page entries.
       Other zero-page entries refer to the old direct list. */
    for(unsigned i=0;i<512;i++)if(!ge_packets[i].pages && !(ge_packets[i].flags&(GE_PACKET_FINAL|GE_PACKET_GRIND_BODY)))ge_packets[i].bank=NULL;
}
void chars_ge_light_reset(void){chars_final_ge_normal_frame_begin();}
void chars_frame_begin(void)
{
    if(!++render_frame_serial)++render_frame_serial;
    grind_me_frame_fenced();
    chars_final_ge_normal_frame_begin();
    final_cel_packet_frame_begin();
    chars_final_floor_clip(NULL,NULL);
    cel_mixed_frame_bytes=0;final_indexed_reset();
    chars_ped_occlusion_query(NULL,NULL);
    chars_material_cache_scope(NULL,0);
    chars_material_instance_scope(NULL,0);
    ped_me_drain();actor_me_drain();
    preparation_begin();chars_pose_frame_begin();
    chars_forget_list_packets();
#if CHAR_GE_SKINNING
    packet_pages_frame();
    memset(ge_packet_pinned,0,sizeof ge_packet_pinned);
    visual_frame_begin();
    final_vertex_search_budget=FINAL_VERTEX_SEARCH_STEPS;
#endif
    ge_packets_active=1;world_planes=NULL;lod_level=0;
}
void chars_frame_end(void){ped_me_drain();actor_me_drain();material_cache_frame_end();ge_packets_active=0;world_planes=NULL;}
void chars_world_frustum(const float planes[6][4]){world_planes=planes;}
void chars_render_profile(unsigned out[4])
{
    out[0]=packet_prepared;out[1]=packet_reused;out[2]=packet_vertices;out[3]=actors_culled;
    packet_prepared=packet_reused=packet_vertices=actors_culled=0;
}
void chars_skin_profile(unsigned out[4])
{
    out[0]=ge_skin_batches;out[1]=ge_skin_vertices;
    out[2]=cpu_skin_batches;out[3]=cpu_skin_vertices;
    ge_skin_batches=ge_skin_vertices=cpu_skin_batches=cpu_skin_vertices=0;
}

void chars_free_lighting(Chars *c)
{
    if(c->lighting)for(unsigned i=0;i<512;i++) {
        if(ge_packets[i].bank==c && ge_packets[i].flags==GE_PACKET_GRIND_BODY)ge_packets[i].bank=NULL;
    }
    free(c->lighting_offsets);c->lighting_offsets=NULL;
    free(c->lighting_image);c->lighting_image=NULL;c->lighting=NULL;
}
static const PlayerLightVertex *batch_lighting(const Chars *c,const JgcBatch *b)
{
    if(!c->lighting)return NULL;
    unsigned offset=c->lighting_offsets ? c->lighting_offsets[b-c->batch]:b->vert_off;
    return offset==~0u ? NULL:c->lighting+offset;
}

static int mark_skater_batches(const Chars *c,unsigned model,unsigned *offsets,unsigned default_mode)
{
    if(model>=c->h->n_chars)return 1;
    const JgcChar *ch=c->chars+model;
    if(ch->bone0>c->h->n_bones || ch->nbones>c->h->n_bones-ch->bone0)return 0;
    for(unsigned j=0;j<ch->nbones;j++){
        const JgcBone *bone=c->bones+ch->bone0+j;
        if(bone->batch0>c->h->n_batches || bone->nbatch>c->h->n_batches-bone->batch0)return 0;
        for(unsigned k=0;k<bone->nbatch;k++) {
            unsigned batch=bone->batch0+k;
            offsets[batch]=(c->batch[batch].flags&8) ? 0:default_mode;
        }
    }
    return 1;
}

static int load_player_lighting(Chars *c,const char *path,int skaters_only)
{
    if(!c->h || c->geometry || c->vert_stride!=28 || c->h->n_verts>100000)return -1;
    FILE *f=fopen(path,"rb");if(!f)return -2;
    unsigned *offsets=NULL;
    unsigned count=c->h->n_verts,header[5];
    unsigned nv=c->lighting_source ? c->source_vertices:c->h->n_verts;
    unsigned nc=c->lighting_source ? c->source_models:c->h->n_chars;
    unsigned hash=c->lighting_source ? c->source_geometry_hash:player_light_geometry_hash(c->verts,nv);
    int valid=fread(header,sizeof header,1,f)==1 && !memcmp(header,"PLT1",4) &&
        header[1]==nv && header[2]==nc && header[3]==hash && header[4]==sizeof(PlayerLightVertex) &&
        !fseek(f,0,SEEK_END) && ftell(f)==(long)(sizeof header+sizeof(PlayerLightVertex)*nv);
    if(valid && skaters_only){
        offsets=malloc(c->h->n_batches*sizeof *offsets);
        if(!offsets){fclose(f);return -3;}
        memset(offsets,255,c->h->n_batches*sizeof *offsets);
        for(unsigned i=0;i<51 && valid;i++)if(i<16 || (i>=22 && i<=25) || (i>=42 && i<=44)){
            /* The ENEMY running trees have source normals in PLT1, but
               legacy sidecars only mark PLAY records for cel lighting. */
            unsigned mode=i>=42 && i<=44 ? 2:0;
            valid=mark_skater_batches(c,i,offsets,mode);
            int low=chars_source_lod_model(c,i,2);
            if(valid && low!=(int)i)valid=mark_skater_batches(c,low,offsets,mode);
        }
        count=0;
        for(unsigned i=0;i<c->h->n_batches && valid;i++)if(offsets[i]!=~0u){
            if(c->batch[i].n_vert>100000-count){valid=0;break;}
            count+=c->batch[i].n_vert;
        }
    }
    PlayerLightVertex *data=valid && count ? malloc(count*sizeof *data):NULL;
    valid=data!=NULL;
    unsigned next_src=~0u,next_dst=0;
    for(unsigned i=0;valid && i<c->h->n_batches;i++){
        const JgcBatch *b=c->batch+i;
        if(offsets && offsets[i]==~0u)continue;
        unsigned default_mode=offsets ? offsets[i]:0;
        unsigned dst=offsets ? next_dst:b->vert_off;
        if(offsets){offsets[i]=dst;next_dst+=b->n_vert;}
        unsigned src=c->lighting_source ? c->lighting_source[i]:b->vert_off;
        if(dst>count || b->n_vert>count-dst || src>nv || b->n_vert>nv-src){valid=0;break;}
        PlayerLightVertex *v=data+dst;
        valid=(src==next_src || !fseek(f,sizeof header+src*sizeof *v,SEEK_SET)) && fread(v,sizeof *v,b->n_vert,f)==b->n_vert;
        next_src=src+b->n_vert;
        for(unsigned k=0;k<b->n_vert && valid;k++)
            valid=!(v[k].flags&~0x103u) && (v[k].flags&3)<=2 && (v[k].flags&3)==(v[0].flags&3) &&
                isfinite(v[k].normal[0]) && isfinite(v[k].normal[1]) && isfinite(v[k].normal[2]);
        if(valid && default_mode && b->n_vert && !(v[0].flags&3))
            for(unsigned k=0;k<b->n_vert;k++)v[k].flags|=default_mode;
    }
    fclose(f);
    if(!valid){free(offsets);free(data);return -3;}
    chars_free_lighting(c);c->lighting_image=(unsigned char *)data;c->lighting=data;c->lighting_offsets=offsets;
    return 0;
}
int chars_load_lighting(Chars *c,const char *path){return load_player_lighting(c,path,0);}
int chars_load_skater_lighting(Chars *c,const char *path){return load_player_lighting(c,path,1);}

static CharPreparationProfile preparation_profile;
void chars_preparation_profile(CharPreparationProfile *out)
{*out=preparation_profile;memset(&preparation_profile,0,sizeof preparation_profile);}
static int preparation_enabled;
#include "char_batch_owners.inc"
static void prepare_render_bounds(Chars *c)
{
    if(c->vert_stride<28 || !c->h->n_bones || c->h->n_bones>65536)return;
    float *radius=malloc(c->h->n_bones*sizeof *radius);
    if(!radius)return; /* Allocation failure means draw, never disappear. */
    for(unsigned i=0;i<c->h->n_bones;i++)radius[i]=-1.f;
    for(unsigned ci=0;ci<c->h->n_chars;ci++) {
        const JgcChar *ch=c->chars+ci;
        if(!ch->nbones)continue; /* empty stable-ID slot in a mission cast */
        if(ch->bone0>c->h->n_bones || ch->nbones>c->h->n_bones-ch->bone0)goto invalid;
        for(unsigned bi=0;bi<ch->nbones;bi++) {
            const JgcBone *bone=c->bones+ch->bone0+bi;
            if(bone->batch0>c->h->n_batches || bone->nbatch>c->h->n_batches-bone->batch0)goto invalid;
            for(unsigned j=0;j<bone->nbatch;j++) {
                const JgcBatch *b=c->batch+bone->batch0+j;
                if(b->vert_off>c->h->n_verts || b->n_vert>c->h->n_verts-b->vert_off)goto invalid;
                for(unsigned k=0;k<b->n_vert;k++) {
                    const unsigned char *v=chars_batch_vertices(c,b)+k*c->vert_stride;
                    unsigned short owner;float xyz[3];memcpy(&owner,v+24,2);memcpy(xyz,v+12,12);
                    if(owner>=ch->nbones)owner=0;
                    for(int axis=0;axis<3;axis++) {
                        if(!isfinite(xyz[axis]))goto invalid;
                        float r=fabsf(xyz[axis]);
                        if(r>radius[ch->bone0+owner])radius[ch->bone0+owner]=r;
                    }
                }
            }
        }
        asset_progress();
    }
    c->render_radius=radius;return;
invalid:
    free(radius);
}

/* Bound every native translation/scale key before runtime posing. Rotations
   preserve Euclidean length; component maxima also contain interpolated
   clips and convex blends. Custom/overlay/shared poses take the exact path. */
static void prepare_motion_bounds(Chars *c,unsigned bytes)
{
    if(!c->render_radius || !c->h->n_chars || c->h->n_chars>4096)return;
    c->motion_radius=malloc(c->h->n_chars*sizeof(float));if(!c->motion_radius)return;
    for(unsigned ci=0;ci<c->h->n_chars;ci++) {
        const JgcChar *ch=c->chars+ci;float reach[CHAR_RENDER_MAX_BONES],scale[CHAR_RENDER_MAX_BONES],radius=0;
        c->motion_radius[ci]=INFINITY;
        if(ch->nbones>CHAR_RENDER_MAX_BONES || ch->motion0>c->h->n_motions || ch->nmotions>c->h->n_motions-ch->motion0)continue;
        for(unsigned bi=0;bi<ch->nbones;bi++) {
            const JgcBone *bone=c->bones+ch->bone0+bi;
            float extent[3]={fabsf(bone->pos[0]),fabsf(bone->pos[1]),fabsf(bone->pos[2])};
            float largest=fmaxf(1.f,fmaxf(fabsf(bone->scl[0]),fmaxf(fabsf(bone->scl[1]),fabsf(bone->scl[2]))));
            for(int k=0;k<3;k++)if(!isfinite(bone->pos[k]) || !isfinite(bone->scl[k]))goto next_character;
            for(unsigned mi=0;mi<ch->nmotions;mi++) {
                unsigned at=c->motions[ch->motion0+mi].chan0;
                if(at>bytes || ch->nbones>(bytes-at)/sizeof(JgcChan))goto next_character;
                const JgcChan *chan=(const JgcChan *)chars_data(c,at)+bi;
                unsigned offset[2]={chan->off_pos,chan->off_scl},count[2]={chan->npos,chan->nscl};
                for(unsigned kind=0;kind<2;kind++) {
                    if(c->h->off_keys>bytes || offset[kind]>bytes-c->h->off_keys || count[kind]>(bytes-c->h->off_keys-offset[kind])/12)goto next_character;
                    const float *keys=(const float *)chars_data(c,c->h->off_keys+offset[kind]);
                    for(unsigned k=0;k<count[kind]*3;k++) {
                        float v=fabsf(keys[k]);if(!isfinite(v))goto next_character;
                        if(kind){if(v>largest)largest=v;}else if(v>extent[k%3])extent[k%3]=v;
                    }
                }
            }
            int parent=bone->parent-(int)ch->bone0;
            if(parent>=(int)bi)goto next_character;
            float ps=parent>=0 ? scale[parent]:1.f;
            scale[bi]=ps*largest*1.0001f;
            reach[bi]=(parent>=0 ? reach[parent]:0.f)+ps*sqrtf(extent[0]*extent[0]+extent[1]*extent[1]+extent[2]*extent[2]);
            float owner=c->render_radius[ch->bone0+bi];
            if(owner>=0){float r=reach[bi]+scale[bi]*owner*1.732051f;if(r>radius)radius=r;}
        }
        c->motion_radius[ci]=radius*1.001f+.05f;
next_character:
        asset_progress();
    }
}

static int read_char_part(SceUID fd,unsigned char *p,unsigned size)
{
    while(size){unsigned count=size>ASSET_READ_CHUNK ? ASSET_READ_CHUNK:size;
        int n=sceIoRead(fd,p,count);if(n<=0)return -3;p+=n;size-=n;asset_progress();}
    return 0;
}
static int char_layout_valid(const JgcHeader *h,unsigned size)
{
    int stride=!memcmp(h->magic,"JGC3",4) ? 40:!memcmp(h->magic,"JGC2",4) ? 28:!memcmp(h->magic,"JGC1",4) ? 24:0;
    if(!stride || h->off_chars<sizeof *h)return 0;
    unsigned offsets[]={h->off_chars,h->off_bones,h->off_batches,h->off_verts,h->off_idx,h->off_tex,h->off_motions,h->off_keys,h->off_pix,size};
    for(unsigned i=0;i<9;i++)if(offsets[i]>offsets[i+1] || (offsets[i]&3))return 0;
    return h->n_chars<=(h->off_bones-h->off_chars)/sizeof(JgcChar) &&
        h->n_bones<=(h->off_batches-h->off_bones)/sizeof(JgcBone) &&
        h->n_batches<=(h->off_verts-h->off_batches)/sizeof(JgcBatch) &&
        h->n_verts<=(h->off_idx-h->off_verts)/(unsigned)stride &&
        h->n_idx<=(h->off_tex-h->off_idx)/2 &&
        h->n_tex<=(h->off_motions-h->off_tex)/sizeof(JgcTex) &&
        h->n_motions<=(h->off_keys-h->off_motions)/sizeof(JgcMotion);
}
/* Optional mesh-only extension. All validation precedes publication; a bad
   directory is an asset error, while an absent directory is legacy mode. */
static int chars_validate_source_lod(Chars *c)
{
    if(c->h->off_chars<80 || memcmp(c->base+68,"JCL1",4))return 1;
    unsigned words[2];memcpy(words,c->base+72,sizeof words);
    unsigned count=words[0],at=words[1];
    if(!count || count>c->h->n_chars || at<80 || (at&3) ||
       at>c->h->off_chars || count>(c->h->off_chars-at)/4)return 0;
    const unsigned *map=(const unsigned *)(c->base+at);
    for(unsigned ci=0;ci<count;ci++)if(map[ci]) {
        unsigned far=map[ci];if(far==ci || far>=c->h->n_chars || (far<count && map[far]))return 0;
        const JgcChar *near=c->chars+ci,*low=c->chars+far;
        if(!near->nbones || near->nbones!=low->nbones || near->motion0!=low->motion0 || near->nmotions!=low->nmotions ||
           near->bone0>c->h->n_bones || near->nbones>c->h->n_bones-near->bone0 ||
           low->bone0>c->h->n_bones || low->nbones>c->h->n_bones-low->bone0)return 0;
        for(unsigned bi=0;bi<near->nbones;bi++) {
            const JgcBone *a=c->bones+near->bone0+bi,*b=c->bones+low->bone0+bi;
            /* Far trees occasionally have different unkeyed bind values
               (and Bomb5 has a different ignore-angle flag). Sampling the
               selected tree preserves those source values while borrowing
               the unchanged channel stream. */
            if((a->parent<0 ? -1:a->parent-(int)near->bone0)!=(b->parent<0 ? -1:b->parent-(int)low->bone0) ||
               b->batch0>c->h->n_batches || b->nbatch>c->h->n_batches-b->batch0)return 0;
        }
    }
    c->source_lod=map;c->source_lod_count=count;return 1;
}
#include "char_texture_wrap.inc"
#include "char_storage.inc"
#include "char_vehicle_shadows.inc"
static int chars_load_storage(Chars *c, const char *path,int sections,unsigned model_mask,const Chars *texture_owner,unsigned slot)
{
    forget_packets(c);memset(c,0,sizeof *c);
#ifdef JGR_CHAR_ALLOC_LIMIT
    char_limit_active=!strncmp(path,"movie",5) || !strncmp(path,"ending",6);
#endif
    SceUID fd=sceIoOpen(path,PSP_O_RDONLY,0777);if(fd<0)return -1;
    SceOff size=sceIoLseek(fd,0,PSP_SEEK_END);JgcHeader header;int result=-3;
    if(size<0 || sceIoLseek(fd,0,PSP_SEEK_SET)<0)goto failed;
    if(size<(SceOff)sizeof header || size>0x02000000){result=-4;goto failed;}
    if(read_char_part(fd,(unsigned char *)&header,sizeof header))goto failed;
    if(!char_layout_valid(&header,(unsigned)size)){result=-4;goto failed;}
    if(model_mask || texture_owner){result=read_char_pages(c,fd,&header,(unsigned)size,model_mask,texture_owner,slot);goto storage_ready;}
    if(sceIoLseek(fd,0,PSP_SEEK_SET)<0){result=-3;goto failed;}
#ifndef JGR_CHAR_SPLIT_ALLOC
    if(!sections)c->base=memalign(64,((unsigned)size+63)&~63u);
#endif
    if(c->base)result=read_char_part(fd,c->base,(unsigned)size);
    else {
        /* Movie/garage/level handoffs fragment the PSP heap. Keep original
           offsets and immutable payloads, allocating the largest sections
           first. No conversion, texture eviction or animation reduction. */
        unsigned offsets[]={0,header.off_verts,header.off_idx,header.off_motions,header.off_pix,(unsigned)size};
        unsigned char *parts[5]={0};unsigned allocated=0;result=-2;
        for(unsigned pass=0;pass<5;pass++) {
            unsigned best=5;
            for(unsigned j=0;j<5;j++)if(!(allocated&(1u<<j)) && (best==5 || offsets[j+1]-offsets[j]>offsets[best+1]-offsets[best]))best=j;
            allocated|=1u<<best;unsigned length=offsets[best+1]-offsets[best];
            if(length && !(parts[best]=memalign(64,(length+63)&~63u))){for(unsigned j=0;j<5;j++)free(parts[j]);
                result=read_char_pages(c,fd,&header,(unsigned)size,0,NULL,0);goto storage_ready;}
        }
        c->base=parts[0];c->vertex_data=parts[1];c->index_data=parts[2];c->motion_data=parts[3];c->texture_data=parts[4];
        for(unsigned j=0;j<5;j++)if((result=read_char_part(fd,parts[j],offsets[j+1]-offsets[j])))goto failed;
    }
storage_ready:
    if(result)goto failed;
    c->h=(JgcHeader *)c->base;
    c->vert_stride=!memcmp(c->h->magic,"JGC3",4) ? 40:!memcmp(c->h->magic,"JGC2",4) ? 28:24;
    c->chars=(JgcChar *)chars_data(c,c->h->off_chars);c->bones=(JgcBone *)chars_data(c,c->h->off_bones);
    c->batch=(JgcBatch *)chars_data(c,c->h->off_batches);c->verts=c->geometry ? NULL:chars_data(c,c->h->off_verts);
    c->idx=c->geometry ? NULL:(unsigned short *)chars_data(c,c->h->off_idx);c->tex=(JgcTex *)(c->texture_metadata ? c->texture_metadata:chars_data(c,c->h->off_tex));
    c->motions=c->h->n_motions ? (JgcMotion *)chars_data(c,c->h->off_motions):NULL;
    if(!chars_validate_source_lod(c)){result=-4;goto failed;}
    for(unsigned i=0;i<c->h->n_tex;i++) {
        unsigned pixels;
        if(!char_texture_span(c->h,c->tex+i,(unsigned)size,&pixels)){result=-4;goto failed;}
    }
    if(c->geometry)JGR_GAME_TRACE("CHAR_ALLOC paged path=%s batches=%u textures=%u\n",path,c->h->n_batches,c->h->n_tex);
    sceIoClose(fd);if(!model_mask && !texture_owner)c->resident_bytes=(unsigned)size;
    int shadows=chars_offset_vehicle_shadows(c,path);
    if(shadows)JGR_GAME_TRACE("VEHICLE_SHADOWS path=%s offset=%.3f meshes=%d\n",path,VEHICLE_SHADOW_LIFT,shadows);
    restore_train_materials(c,path);restore_actor_glow(c);prepare_char_samplers(c);
    prepare_render_bounds(c);prepare_motion_bounds(c,(unsigned)size);prepare_batch_owners(c);
    const char *name=strrchr(path,'/');name=name ? name+1:path;
    /* The parked vehicles and the health pickup carry their own levels. */
    if((love_model_mips && love_model_uses_source_pages(name)) ||
       (model_texture_stage==6 && !strcmp(name,"cans.jgc")))
        chars_source_pages(c,1);
    load_ped_native(c,path);sceKernelDcacheWritebackAll();return 0;
failed:
    sceIoClose(fd);chars_free(c);return result;
}
int chars_load(Chars *c,const char *path){return chars_load_storage(c,path,0,0,NULL,0);}
int chars_load_rows(Chars *c,const char *path,unsigned mask){return chars_load_storage(c,path,0,mask,NULL,0);}
int chars_load_sections(Chars *c,const char *path){return chars_load_storage(c,path,1,0,NULL,0);}

int chars_load_sharing(Chars *c,const char *path,const Chars *owner,unsigned slot)
{return chars_load_storage(c,path,0,0,owner,slot);}

#include "char_roster.inc"

void chars_update(Chars *c, float dt) { c->frame += dt * 30.0f; }

/* ---- row-major 4x4 helpers ---- */
static void m_ident(float *m) { for (int i = 0; i < 16; i++) m[i] = (i % 5 == 0) ? 1.f : 0.f; }
#include "render_math.h"
#define m_mul render_affine_multiply
#define node_matrix chars_local_matrix
#include "char_preparation.inc"
static void gu_model(const float *m){ge_submit_model(m);}
void chars_mesh_matrices(const Chars *c,const JgcChar *ch,int motion,float frame,
                         const float root[16],float mats[64][16])
{
    if(ch->nbones>64)return;
    unsigned started=render_clock();RenderMathState math;render_math_begin(&math);
    for(unsigned i=0;i<ch->nbones;i++) {
        CharPose pose;float local[16] __attribute__((aligned(16)));
        chars_sample_pose(c,ch,motion,frame,i,&pose);
        node_matrix(local,pose.ev,pose.pos,pose.ang,pose.scl);
        int parent=c->bones[ch->bone0+i].parent-(int)ch->bone0;
        render_affine_multiply(mats[i],parent>=0 ? mats[parent] : root,local);
    }
    render_math_end(&math);vfpu_profile_attachment(render_clock()-started,ch->nbones);
}
void chars_pose_mesh_matrices(const Chars *c,const JgcChar *ch,const CharPose *pose,
                              const float root[16],float mats[64][16])
{
    if(ch->nbones>64)return;
    unsigned started=render_clock();RenderMathState math;render_math_begin(&math);
    for(unsigned i=0;i<ch->nbones;i++) {
        float local[16] __attribute__((aligned(16)));node_matrix(local,pose[i].ev,pose[i].pos,pose[i].ang,pose[i].scl);
        int parent=c->bones[ch->bone0+i].parent-(int)ch->bone0;
        render_affine_multiply(mats[i],parent>=0 ? mats[parent]:root,local);
    }
    render_math_end(&math);vfpu_profile_attachment(render_clock()-started,ch->nbones);
}
#define VFMT (GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_INDEX_16BIT | GU_TRANSFORM_3D)
typedef SourceLitVertex DrawVert;
static DrawVert cached_skin_vertices[CHAR_CPU_SKIN_VERTICES] __attribute__((aligned(16)));
static float cpu_cel_values[CHAR_CPU_SKIN_VERTICES];
static unsigned char cpu_cel_exact[CHAR_CPU_SKIN_VERTICES/8];
static DrawVert *publish_vertices(const void *src,unsigned count)
{
    DrawVert *out=sceGuGetMemory(count*sizeof *out);
    /* Aligned word stores avoid libc's partial-word read/modify/write
       copies into the uncached GU command/vertex arena. */
    for(unsigned i=0;i<count*sizeof *out/4;i++) {
        unsigned word;memcpy(&word,(const unsigned char *)src+4*i,4);
        ((unsigned *)out)[i]=word;
    }
    return out;
}
typedef struct { float u, v; unsigned color; float x, y, z; unsigned short bone, pad; } SkinVert;
static float environment_view[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
static int source_lighting_enabled;
static float recovery_offset[3];
static int recovery_active;
/* For a baked channel the original calculation is trunc((v/255 + offset)*255).
   Away from an integer boundary this is exactly v + floor(offset*255),
   clipped to a byte. Saturated ramps cover both signs without accessing
   or rewriting a 256-entry float-to-byte palette every pulse. */
static unsigned char recovery_ramp[3*256];
static const unsigned char *recovery_channels[3];
static void player_material_pulse(float strength,int damage)
{
    recovery_active=strength>0.f;
    if(!recovery_active)return;
    recovery_offset[0]=damage ? strength:-strength;
    recovery_offset[1]=-strength;
    recovery_offset[2]=-recovery_offset[0];
    if(!recovery_ramp[511]) {
        for(unsigned i=0;i<256;i++)recovery_ramp[256+i]=(unsigned char)i;
        memset(recovery_ramp+512,255,256);
    }
    int whole=255;
    if(strength<1.f) {
        float shift=strength*255.f;
        whole=(int)shift;
        float fraction=shift-whole;
        /* The error from normalizing a byte, adding a [0,1] offset and
           scaling it back is below .0001 byte. At a rounding boundary,
           preserve the original float operations for both signs. */
        if(fraction<=.001f || fraction>=.999f) {
            recovery_channels[0]=NULL;
            return;
        }
    }
    const unsigned char *add=recovery_ramp+256+whole;
    const unsigned char *sub=recovery_ramp+(255-whole);
    recovery_channels[0]=damage ? add:sub;
    recovery_channels[1]=sub;
    recovery_channels[2]=damage ? sub:add;
}
void chars_recovery_flash(float strength){player_material_pulse(strength,0);}
void chars_damage_flash(float strength){player_material_pulse(strength,1);}
static unsigned recovery_colour(unsigned colour)
{
    if(!recovery_channels[0]) {
        const float white[3]={1,1,1};
        return source_light_colour_offset(colour,white,1.f,recovery_offset);
    }
    return (colour&0xff000000u)|recovery_channels[0][colour&255]|
        ((unsigned)recovery_channels[1][(colour>>8)&255]<<8)|((unsigned)recovery_channels[2][(colour>>16)&255]<<16);
}
static int event_actor_material;
static const float (*movie_cel_guard)[4];
static const CharLight *hud_normal_light;
static const CharLight *scene_light[2];
static int material_uv_texture=-1;
static float material_uv_u,material_uv_v;
void chars_material_uv_offset(int texture,float u,float v)
{material_uv_texture=texture;material_uv_u=u;material_uv_v=v;}
static const unsigned short *external_pixels;static unsigned external_width,external_height;
void chars_external_texture(const unsigned short *pixels,unsigned width,unsigned height)
{external_pixels=pixels;external_width=width;external_height=height;}
void chars_scene_lighting(const CharLight *normal,const CharLight *cel){scene_light[0]=normal;scene_light[1]=cel;}
static const CharLight *skater_stage;
void chars_skater_stage(const CharLight lights[2]){skater_stage=lights;}
CharSkaterScope chars_skater_begin(const void *owner)
{
    CharSkaterScope saved={scene_light[0],scene_light[1],grind_body_actor,source_lighting_enabled,player_mesh_scope};
    if(skater_stage){
        if(!scene_light[0])scene_light[0]=skater_stage;
        if(!scene_light[1])scene_light[1]=skater_stage+1;
    }
    source_lighting_enabled=1;player_mesh_scope=1;grind_body_actor=owner;
    return saved;
}
void chars_skater_end(CharSkaterScope saved)
{
    scene_light[0]=saved.normal;scene_light[1]=saved.cel;
    source_lighting_enabled=saved.source;player_mesh_scope=saved.mesh;grind_body_actor=saved.actor;
}
static float *cel_values;
static unsigned char *cel_exact;
static struct {
    const Chars *bank;const JgcChar *ch;const JgcBatch *batch;
    float diffuse,ambient,local[CHAR_RENDER_MAX_BONES][3];
} cel_source;
/* The light and posed hierarchy are immutable during one actor draw.
   Reuse the exact transformed light across that actor's material strips. */
static unsigned char cel_local_valid[CHAR_RENDER_MAX_BONES/8];
#include "source_local_light.h"
static SourceLocalLightKey local_light_key;
/* Hosts can exercise the production native split policy without enabling
   PSP GU/VFPU code. The default policy is unchanged on either platform. */
#ifndef JGR_CEL_NATIVE_SPLIT
#if defined(__PSP__) && !defined(JGR_CEL_EXACT_SPLIT)
#define JGR_CEL_NATIVE_SPLIT 1
#else
#define JGR_CEL_NATIVE_SPLIT 0
#endif
#endif
#ifndef JGR_FINAL_CEL_ESTIMATE_REUSE
#ifdef __PSP__
#define JGR_FINAL_CEL_ESTIMATE_REUSE 1
#else
#define JGR_FINAL_CEL_ESTIMATE_REUSE 0
#endif
#endif
#if JGR_FINAL_CEL_ESTIMATE_REUSE && JGR_CEL_NATIVE_SPLIT && !defined(JGR_LIGHT_REFERENCE)
static int final_cel_estimate_enabled=1;
static inline float final_cel_estimate(const float local[3],const float normal[3],
    float diffuse,float ambient,unsigned *resolved)
{
    float error,value=source_light_estimate(local,normal,diffuse,ambient,&error);
    /* The old side classifier accepts this very estimate. Its sign and
       bits therefore also equal the later native boundary calculation. */
    if(isfinite(value) && isfinite(error) && fabsf(value)>error) {
        *resolved=1;return value;
    }
    return source_light_cel_side(local,normal,diffuse,ambient);
}
#endif
#ifndef JGR_FINAL_CEL_RESOLVED_PREPASS
#ifdef __PSP__
#define JGR_FINAL_CEL_RESOLVED_PREPASS 1
#else
#define JGR_FINAL_CEL_RESOLVED_PREPASS 0
#endif
#endif
#if JGR_FINAL_CEL_RESOLVED_PREPASS
/* Scratch for this skin_batch/draw_skin pair, never a retained cache key.
   Full-cache early returns leave it false rather than adding a new scan. */
static int final_cel_resolved_prepass_enabled=1;
static unsigned cel_prepared_all_resolved;
#ifdef JGR_TEST_CEL_RESOLVED_PREPASS
static unsigned cel_prepass_skipped_batches,cel_prepass_skipped_cuts,cel_prepass_checked_corners;
#endif
#endif
static float final_indexed_resolved(unsigned index,float value);
static float exact_cel_value(unsigned index)
{
    unsigned mask=1u<<(index&7);
    if(cel_exact[index>>3]&mask)return cel_values[index];
    const Chars *c=cel_source.bank;
    const SkinVert *src=(const SkinVert *)(chars_batch_vertices(c,cel_source.batch)+index*c->vert_stride);
    const PlayerLightVertex *retained=batch_lighting(c,cel_source.batch);
    if(retained)retained+=index;
    cel_exact[index>>3]|=mask;
    if(!(retained ? retained->flags&0x100:src->pad&1))return final_indexed_resolved(index,cel_values[index]=1.f);
    unsigned bone=src->bone<cel_source.ch->nbones ? src->bone:0;
    const float *normal=retained ? retained->normal:(const float *)((const unsigned char *)src+28);
    return final_indexed_resolved(index,cel_values[index]=source_light_value(cel_source.local[bone],normal,cel_source.diffuse,cel_source.ambient,1));
}
/* Split position of a boundary vertex. The PSP uses the native-float
   light value: 2,700 cel triangles per character-selection frame each
   needed three ordered binary64 kernels, 10 ms of a 41 ms frame. The
   recorded side keeps the sign, so an ambiguous vertex still lands on
   the side the binary64 kernel chose and the cut stays consistent. The
   boundary moves by far less than a pixel. Hosts keep the exact value. */
static float cel_boundary_value(unsigned index)
{
#if JGR_CEL_NATIVE_SPLIT
    unsigned mask=1u<<(index&7);
    if(cel_exact[index>>3]&mask)return cel_values[index];
    const Chars *c=cel_source.bank;
    const SkinVert *src=(const SkinVert *)(chars_batch_vertices(c,cel_source.batch)+index*c->vert_stride);
    const PlayerLightVertex *retained=batch_lighting(c,cel_source.batch);
    if(retained)retained+=index;
    cel_exact[index>>3]|=mask;
    if(!(retained ? retained->flags&0x100:src->pad&1))return final_indexed_resolved(index,cel_values[index]=1.f);
    unsigned bone=src->bone<cel_source.ch->nbones ? src->bone:0;
    const float *normal=retained ? retained->normal:(const float *)((const unsigned char *)src+28);
    float error,value=source_light_estimate(cel_source.local[bone],normal,cel_source.diffuse,cel_source.ambient,&error);
    int side=cel_values[index]>0;
    if(!isfinite(value) || !isfinite(error) || (value>0)!=side)value=side ? error:-error;
    return final_indexed_resolved(index,cel_values[index]=value);
#else
    return exact_cel_value(index);
#endif
}
void chars_source_lighting(int enabled){source_lighting_enabled=enabled;}
void chars_hud_normal_lighting(const CharLight *light){hud_normal_light=light;}
void chars_spray_hud_lighting(int enabled)
{
    /* 04165c uses a forward light (+Z in Ninja, -Z in the PSP HUD view). */
    static const CharLight cue={{0,0,-1},1,.5f,{0xffffffff,0},1};
    chars_hud_normal_lighting(enabled ? &cue:NULL);
}
void chars_environment_view(const float *view){memcpy(environment_view,view,sizeof environment_view);}

#include "char_material_cache.inc"
#include "grind_piece_cache.h"
#if JGR_GRIND_PIECE_REUSE
typedef char GrindPieceDrawVertSize[sizeof(DrawVert)==GRIND_PIECE_VERTEX_BYTES ? 1:-1];
static GrindPieceCache *grind_piece_cache;
static unsigned grind_piece_placement;
void chars_grind_piece_scope(GrindPieceCache *cache,unsigned placement)
{
    grind_piece_cache=cache;grind_piece_placement=placement;
}
#endif
#include "char_prop_me.inc"
#include "char_prop_work.inc"
#include "char_final_vertex.inc"
#include "char_final_indexed.inc"
#include "char_final_cel_packet.inc"
/* Garage room: batches under bones whose pose never changes over the room
   motion are skinned ONCE into resident GE-readable storage and drawn from
   there. The caller scopes it around the room passes only; lighting, guard
   codes and near-plane clipping still run every frame on the same output. */
static const Chars *static_cache_bank;static const unsigned char *static_cache_bones;
static DrawVert *static_cache_vertices;static unsigned *static_cache_offsets; /* per batch: offset+1, 0 = not cached */
static unsigned static_cache_capacity,static_cache_used,static_cache_hits,static_cache_fills;
static int static_cache_active;static unsigned skin_batch_bone=~0u;
static void static_cache_release(void)
{
    free(static_cache_vertices);free(static_cache_offsets);static_cache_vertices=NULL;static_cache_offsets=NULL;
    static_cache_bank=NULL;static_cache_bones=NULL;static_cache_capacity=static_cache_used=0;static_cache_active=0;
}
int chars_static_cache_prepare(const Chars *c,const unsigned char *bones,unsigned vertices)
{
    static_cache_release();
    if(!c || !c->h || !bones || !vertices)return -1;
    static_cache_offsets=calloc(c->h->n_batches,sizeof *static_cache_offsets);
    static_cache_vertices=malloc(vertices*sizeof *static_cache_vertices);
    if(!static_cache_offsets || !static_cache_vertices){static_cache_release();return -1;}
    static_cache_bank=c;static_cache_bones=bones;static_cache_capacity=vertices;return 0;
}
void chars_static_cache_scope(int active){static_cache_active=active && static_cache_bank!=NULL;}
void chars_static_cache_profile(unsigned out[2]){out[0]=static_cache_hits;out[1]=static_cache_fills;static_cache_hits=static_cache_fills=0;}
static int static_cache_slot(const Chars *c,const JgcChar *ch,const JgcBatch *b)
{
    if(!static_cache_active || static_cache_bank!=c || skin_batch_bone>=ch->nbones)return -1;
    if(!(static_cache_bones[skin_batch_bone>>3]&(1u<<(skin_batch_bone&7))))return -1;
    if(c->vert_stride!=40 || c->lighting || (b->flags&2048) || recovery_active || event_actor_material || hud_normal_light ||
       source_lighting_enabled || hud_reciprocal_scale!=1.f || hud_depth_shift!=0.f)return -1;
    if(scene_light[0] && !(b->flags&8) && ((b->flags>>12)&3)==2)return -1; /* cel batches carry per-vertex sides */
    unsigned slot=(unsigned)(b-c->batch);
    return slot<c->h->n_batches ? (int)slot:-1;
}
unsigned chars_static_bones(const Chars *c,int ci,int motion,unsigned char *mask,unsigned *cacheable)
{
    if(cacheable)*cacheable=0;
    if(!c || !c->h || !mask || (unsigned)ci>=c->h->n_chars)return 0;
    const JgcChar *ch=c->chars+ci;
    memset(mask,0,(CHAR_RENDER_MAX_BONES+7)/8);
    if(ch->nbones>CHAR_RENDER_MAX_BONES || motion<0 || (ch->nmotions && (unsigned)motion>=ch->nmotions))return 0;
    /* A bank without motions draws its rest pose: every bone is static. */
    int mi=ch->nmotions ? (int)ch->motion0+motion:-1;unsigned frames=mi>=0 ? c->motions[mi].nframes:0;
    unsigned char local[(CHAR_RENDER_MAX_BONES+7)/8];memset(local,0,sizeof local);
    for(unsigned b=0;b<ch->nbones;b++) {
        CharPose first,pose;int constant=1;
        if(frames)chars_sample_pose(c,ch,mi,0.f,b,&first);
        for(unsigned f=1;f<frames && constant;f++) {
            chars_sample_pose(c,ch,mi,(float)f,b,&pose);
            if(memcmp(pose.pos,first.pos,sizeof pose.pos) || memcmp(pose.ang,first.ang,sizeof pose.ang) ||
               memcmp(pose.scl,first.scl,sizeof pose.scl) || pose.ev!=first.ev)constant=0;
        }
        if(constant)local[b>>3]|=1u<<(b&7);
    }
    /* An animated ancestor moves every descendant. Iterate to a fixed point
       so the hierarchy order does not matter. */
    memcpy(mask,local,sizeof local);
    for(unsigned round=0;round<ch->nbones;round++) {
        int changed=0;
        for(unsigned b=0;b<ch->nbones;b++) {
            if(!(mask[b>>3]&(1u<<(b&7))))continue;
            int parent=c->bones[ch->bone0+b].parent;
            if(parent>=0)parent-=(int)ch->bone0;
            if(parent>=0 && ((unsigned)parent>=ch->nbones || !(mask[parent>>3]&(1u<<(parent&7))))){mask[b>>3]&=~(1u<<(b&7));changed=1;}
        }
        if(!changed)break;
    }
    unsigned count=0;
    for(unsigned b=0;b<ch->nbones;b++) {
        if(!(mask[b>>3]&(1u<<(b&7))))continue;
        count++;
        const JgcBone *bone=c->bones+ch->bone0+b;
        for(unsigned j=0;j<bone->nbatch && cacheable;j++) {
            const JgcBatch *batch=c->batch+bone->batch0+j;
            if(c->vert_stride==40 && !(batch->flags&2048) && ((batch->flags&8) || ((batch->flags>>12)&3)!=2))*cacheable+=batch->n_vert;
        }
    }
    return count;
}
static DrawVert *skin_batch(Chars *c, const JgcChar *ch, const JgcBatch *b, float mats[][16])
{
    final_indexed_current=NULL;
#if JGR_FINAL_CEL_RESOLVED_PREPASS
    cel_prepared_all_resolved=0;
#endif
#if JGR_ACTOR_TIMING_FORCE
    unsigned lookup_started=render_clock();
#endif
    GePacket *final_cache=final_cel_packet_pending(c,b) ? NULL:final_vertex_lookup(c,ch,b,mats);
#if JGR_ACTOR_TIMING_FORCE
    final_cache_lookup_us+=render_clock()-lookup_started;
#endif
    if(final_cache && final_cache->count)return cached_skin_vertices;
    int static_slot=static_cache_slot(c,ch,b);
    if(static_slot>=0 && static_cache_offsets[static_slot]) {
        cel_values=NULL;static_cache_hits++;
        return static_cache_vertices+static_cache_offsets[static_slot]-1;
    }
    MaterialCacheEntry *cache=material_cache_lookup(c,b);
    if(cache && cache->bank) {
        DrawVert *resident=material_cache_resident(cache,1);
        if(resident){cel_values=NULL;return resident;}
        memcpy(cached_skin_vertices,material_cache_vertices+cache->first,b->n_vert*sizeof(DrawVert));
        cel_values=NULL;
        return cached_skin_vertices;
    }
#if JGR_GRIND_PIECE_REUSE
    int piece_owner=-1;
    const CharLight *piece_light=NULL;
    if(grind_piece_cache && scene_light[0] && !recovery_active && !event_actor_material &&
       !hud_normal_light && hud_reciprocal_scale==1.f && hud_depth_shift==0.f){
        piece_owner=grind_piece_owner(c,ch,b);
        if(piece_owner>=0){
            if(!(b->flags&8) && ((b->flags>>12)&3))piece_light=scene_light[0];
            if(grind_piece_read(grind_piece_cache,grind_piece_placement,b,mats[piece_owner],
                                piece_light,cached_skin_vertices)){
                cel_values=NULL;
                return cached_skin_vertices;
            }
        }
    }
#endif
    unsigned started=render_clock();
    cpu_skin_batches++;cpu_skin_vertices+=b->n_vert;
    const unsigned char *vertices=chars_batch_vertices(c,b);
    DrawVert *dst = b->n_vert<=CHAR_CPU_SKIN_VERTICES ? cached_skin_vertices:sceGuGetMemory(b->n_vert*sizeof *dst);
    int lighting=source_lighting_enabled && c->vert_stride==40 && !(b->flags&8) ? (b->flags>>12)&3:0;
    const PlayerLightVertex *retained=batch_lighting(c,b);
    if(source_lighting_enabled && retained && b->n_vert && !(b->flags&8))lighting=retained[0].flags&3;
    if(scene_light[0] && c->vert_stride==40 && !(b->flags&8))lighting=(b->flags>>12)&3;
    if(lighting && event_actor_material)lighting=2; /* 0cc7c8: primary typed body uses mode 0. */
    /* 23471e consumes the vertex-cache intensity for the cue and rank
       strips even when their strip bit 0 is set. */
    if(hud_normal_light && c->vert_stride==40)lighting=1;
    cel_values=lighting==2 ? (b->n_vert<=CHAR_CPU_SKIN_VERTICES ? cpu_cel_values:sceGuGetMemory(b->n_vert*sizeof(float))):NULL;
    float direction[3]={.09f,.84f,-.01f},local_light[3]={0};unsigned light_bone=~0u;
    if(lighting==2){direction[0]=-.01f;direction[1]=-.6f;direction[2]=.04f;}
    else if(lighting && !hud_normal_light) {float length=sqrtf((direction[0]*direction[0]+direction[1]*direction[1])+direction[2]*direction[2]);for(int k=0;k<3;k++)direction[k]/=length;}
    const CharLight *light=hud_normal_light ? hud_normal_light:lighting ? scene_light[lighting==2]:NULL;
    if(light){memcpy(direction,light->direction,12);if(lighting!=2 && !light->raw_direction){float n=sqrtf(direction[0]*direction[0]+direction[1]*direction[1]+direction[2]*direction[2]);if(n>0)for(int j=0;j<3;j++)direction[j]/=n;}}
    float diffuse=light ? light->diffuse:lighting==2 ? 1.f:.95f;
    float ambient=light ? light->ambient:lighting==2 ? 0.f:.73f;
    float rgb[3]={.64f,.83f,1.f};
    if(light)for(int j=0;j<3;j++)rgb[j]=((light->color[0]>>(16-j*8))&255)/255.f;
    SourceNormalPalette normal_palette;
    if(lighting && lighting!=2 && !recovery_active)source_normal_palette_begin(&normal_palette,rgb,ambient);
    if(lighting)source_local_light_begin(&local_light_key,direction,cel_local_valid,sizeof cel_local_valid);
    if(cel_values) {
        cel_exact=b->n_vert<=CHAR_CPU_SKIN_VERTICES ? cpu_cel_exact:sceGuGetMemory((b->n_vert+7)/8);
        memset(cel_exact,0,(b->n_vert+7)/8);
        cel_source.bank=c;cel_source.ch=ch;cel_source.batch=b;
        cel_source.diffuse=diffuse;cel_source.ambient=ambient;
    }
    const unsigned short *indexed=final_indexed_current=final_indexed_batch(c,ch,b);
    unsigned indexed_reused=0;
#if JGR_FINAL_CEL_ESTIMATE_REUSE && JGR_CEL_NATIVE_SPLIT && !defined(JGR_LIGHT_REFERENCE)
    const FinalIndexedPlan *estimate_plan=c->indexed_prepare;
    int retain_estimate=final_cel_estimate_enabled && lighting==2 && estimate_plan &&
        estimate_plan->header==c->h && !retained && !recovery_active && !event_actor_material &&
        !hud_normal_light && !scene_light[0] && !scene_light[1] && !(b->flags&2048) &&
        hud_reciprocal_scale==1.f && hud_depth_shift==0.f;
#if JGR_FINAL_CEL_RESOLVED_PREPASS
    cel_prepared_all_resolved=final_cel_resolved_prepass_enabled && retain_estimate;
#endif
#endif
    for (unsigned i = 0; i < b->n_vert; i++) {
        const SkinVert *src=(const SkinVert *)(vertices+i*c->vert_stride);
        unsigned bi = src->bone < ch->nbones ? src->bone : 0;
        const float *m = mats[bi]; float x = src->x, y = src->y, z = src->z;
        dst[i].u = src->u; dst[i].v = src->v; dst[i].color = src->color;
        unsigned shared_id=indexed ? indexed[i]:FINAL_INDEXED_NONE;
        FinalIndexedValue *shared=shared_id!=FINAL_INDEXED_NONE ? final_indexed_work.value+shared_id:NULL;
        if(shared && (shared->generation&FINAL_INDEXED_GENERATION)==final_indexed_generation) {
            dst[i].x=shared->x;dst[i].y=shared->y;dst[i].z=shared->z;dst[i].color=shared->color;
            if(cel_values) {
                cel_values[i]=shared->cel;
#if JGR_FINAL_CEL_RESOLVED_PREPASS
                if(cel_prepared_all_resolved && ((shared->generation&FINAL_INDEXED_EXACT) ?
                   !isfinite(shared->cel):((src->pad&1) || shared->cel!=1.f)))cel_prepared_all_resolved=0;
#endif
                if(shared->generation&FINAL_INDEXED_EXACT) {
                    cel_exact[i>>3]|=1u<<(i&7);final_indexed_profile.boundary_hits++;
                } else if((src->pad&1) && light_bone!=bi) {
                    /* A normal-lit strip may have replaced this bone's
                       local light since the shared cel side was prepared. */
                    source_local_light(local_light,cel_source.local,cel_local_valid,bi,m,direction);light_bone=bi;
                }
            }
            indexed_reused++;continue;
        }
        uint32_t material=lighting && retained ? retained[i].material:src->color;
        if(lighting)dst[i].color=material;
        if(lighting && (retained ? retained[i].flags&0x100:src->pad&1)) {
            const float *n=retained ? retained[i].normal:(const float *)((const unsigned char *)src+28);
            /* World/view rotations cancel algebraically in M^T * L.
               Retain scale (no inverse-transpose normalization): source
               2337b4/2956e0 deliberately transform the light this way. */
            if(light_bone!=bi) {
                source_local_light(local_light,cel_source.local,cel_local_valid,bi,m,direction);
                light_bone=bi;
            }
            if(lighting==2) {
#if JGR_FINAL_CEL_ESTIMATE_REUSE && JGR_CEL_NATIVE_SPLIT && !defined(JGR_LIGHT_REFERENCE)
                unsigned resolved=0;
                cel_values[i]=retain_estimate ? final_cel_estimate(local_light,n,diffuse,ambient,&resolved):
                    source_light_cel_side(local_light,n,diffuse,ambient);
                if(resolved)cel_exact[i>>3]|=1u<<(i&7);
#if JGR_FINAL_CEL_RESOLVED_PREPASS
                else cel_prepared_all_resolved=0;
#endif
#else
                cel_values[i]=source_light_cel_side(local_light,n,diffuse,ambient);
#endif
            }
            /* The HUD emitters supply a PVR face colour and a separate vertex
               intensity. Saturation happens before their product. */
            else if(hud_normal_light)dst[i].color=source_light_colour(material,rgb,
                fminf(1.f,source_light_value(local_light,n,diffuse,ambient,0)));
            else dst[i].color=recovery_active ?
                source_light_colour_offset(material,rgb,source_light_value(local_light,n,diffuse,ambient,0),recovery_offset):
                source_light_normal_colour_cached(material,&normal_palette,local_light,n,diffuse);
        } else if(cel_values)cel_values[i]=1; /* 2957a4: no-normal side=1, intensity=1 */
        else if(recovery_active)dst[i].color=recovery_colour(dst[i].color);
        if((b->flags&2048) && c->vert_stride==40) {
            const float *n=(const float *)((const unsigned char *)src+28);float world[3];
            /* 256900 transforms the original normal with w=0, without
               normalization. 24d94c maps cached view XY to .5*n + .5.
               Ninja's screen-down camera Y is the opposite of PSP's. */
            for(int r=0;r<3;r++)world[r]=m[r*4]*n[0]+m[r*4+1]*n[1]+m[r*4+2]*n[2];
            float nx=environment_view[0]*world[0]+environment_view[1]*world[1]+environment_view[2]*world[2];
            float ny=environment_view[4]*world[0]+environment_view[5]*world[1]+environment_view[6]*world[2];
            dst[i].u=.5f*nx+.5f;dst[i].v=-.5f*ny+.5f;
        }
        dst[i].x = m[0]*x + m[1]*y + m[2]*z + m[3];
        dst[i].y = m[4]*x + m[5]*y + m[6]*z + m[7];
        dst[i].z = m[8]*x + m[9]*y + m[10]*z + m[11];
        if((hud_reciprocal_scale!=1.f || hud_depth_shift!=0.f) && dst[i].z<0.f){
            /* 02f000 / 0ba260 operate on the already projected PVR
               reciprocal Z. PSP needs equivalent virtual vertices: change
               XYZ together so its x/z and y/z projection does not move. */
            float reciprocal=-1.f/dst[i].z;
            reciprocal*=hud_reciprocal_scale;
            reciprocal/=1.f-hud_depth_shift*reciprocal;
            float z=-1.f/reciprocal,ratio=z/dst[i].z;
            dst[i].x*=ratio;dst[i].y*=ratio;dst[i].z=z;
        }
        if(shared) {
            shared->x=dst[i].x;shared->y=dst[i].y;shared->z=dst[i].z;shared->color=dst[i].color;
            shared->cel=cel_values ? cel_values[i]:0.f;shared->generation=final_indexed_generation;
#if JGR_FINAL_CEL_ESTIMATE_REUSE && JGR_CEL_NATIVE_SPLIT && !defined(JGR_LIGHT_REFERENCE)
            if(cel_values && (cel_exact[i>>3]&(1u<<(i&7))))shared->generation|=FINAL_INDEXED_EXACT;
#endif
        }
    }
    if(indexed) {
        final_indexed_profile.reused_vertices+=indexed_reused;
        final_indexed_profile.prepared_vertices+=b->n_vert-indexed_reused;
    }
    if(final_cache)final_vertex_store(final_cache,c,ch,b,mats,dst);
#if JGR_GRIND_PIECE_REUSE
    if(piece_owner>=0)
        grind_piece_store(grind_piece_cache,grind_piece_placement,b,mats[piece_owner],piece_light,dst);
#endif
    if(cache && material_cache_store(cache,c,b,dst)) {
        DrawVert *resident=material_cache_resident(cache,0);
        if(resident){cpu_skin_us+=render_clock()-started;return resident;}
    }
    if(static_slot>=0 && !cel_values && static_cache_used+b->n_vert<=static_cache_capacity) {
        DrawVert *keep=static_cache_vertices+static_cache_used;
        memcpy(keep,dst,b->n_vert*sizeof *keep);
#ifdef __PSP__
        sceKernelDcacheWritebackRange(keep,b->n_vert*sizeof *keep);
#endif
        static_cache_offsets[static_slot]=static_cache_used+1;static_cache_used+=b->n_vert;static_cache_fills++;
        cpu_skin_us+=render_clock()-started;
        return keep;
    }
    cpu_skin_us+=render_clock()-started;
    return dst;
}
/* PSP submission adapter: Ninja cache vertices have one owner bone, even
   when a triangle spans several bones. Preserve those owners with exact
   unit weights, instead of multiplying every vertex on the CPU. At most
   eight different bones fit a GE palette; wider batches retain the CPU
   path. No pose, animation, mesh, UV or physics data is approximated.

   Lighting, environment UVs, CPU clipping and HUD reciprocal-depth edits
   still need their original CPU kernels. Do not silently bypass them. */
/* Scoped to one immutable posed actor. Consecutive strips often use the
   same owner bones; the GE retains its palette until we replace a slot. */
typedef struct { unsigned valid;unsigned short bone[8];unsigned transformed; } GePalette;
static unsigned bone_uploads,bone_reused;
static CharWorkStats work_window[CHAR_WORK_COUNT],work_totals[CHAR_WORK_COUNT];
void chars_work_begin(CharWorkStats *mark)
{
    *mark=(CharWorkStats){.total_us=render_clock(),.pose_us=pose_us,.bounds_us=bounds_us,
        .packet_us=packet_us,.skin_us=ge_skin_us,.bones=posed_bones,
        .bone_uploads=bone_uploads,.skin_draws=ge_skin_batches+ped_shared_skin_draws,
        .skin_vertices=ge_skin_vertices+ped_shared_skin_vertices,
        .cpu_skin_us=cpu_skin_us,.culled=actors_culled};
}
void chars_work_end(unsigned kind,const CharWorkStats *mark)
{
    if(kind>=CHAR_WORK_COUNT)return;
    CharWorkStats now;chars_work_begin(&now);
    CharWorkStats *window=work_window+kind,*total=work_totals+kind;
    window->calls++;total->calls++;
#define CHAR_WORK_DELTA(field) do {unsigned delta=now.field-mark->field;window->field+=delta;total->field+=delta;} while(0)
    CHAR_WORK_DELTA(total_us);CHAR_WORK_DELTA(pose_us);CHAR_WORK_DELTA(bounds_us);
    CHAR_WORK_DELTA(packet_us);CHAR_WORK_DELTA(skin_us);CHAR_WORK_DELTA(bones);
    CHAR_WORK_DELTA(bone_uploads);CHAR_WORK_DELTA(skin_draws);CHAR_WORK_DELTA(skin_vertices);
    CHAR_WORK_DELTA(cpu_skin_us);CHAR_WORK_DELTA(culled);
#undef CHAR_WORK_DELTA
}
void chars_work_profile(CharWorkStats out[CHAR_WORK_COUNT])
{memcpy(out,work_window,sizeof work_window);memset(work_window,0,sizeof work_window);}
void chars_work_totals(CharWorkStats out[CHAR_WORK_COUNT])
{memcpy(out,work_totals,sizeof work_totals);}
/* GE evaluates every palette weight, including zero weights. Bound merged
   palettes to four bones so a crowd does not multiply vertex work by eight.
   An individual authored strip may still need the full eight-bone palette. */
#ifndef CHAR_GE_GROUP_BONES
#define CHAR_GE_GROUP_BONES 4
#endif
/* Every posed model outside the player's and the pedestrians' scopes
   (officers, vehicles, rival gang members, traffic, props, pickups): the
   strip runs of a packet's own triangle order are sent as strips, as the
   player's are (char_packet_runs). The same triangles in the same order;
   at the Shibuya GG roadblock four parked police vehicles 5,370 -> 3,034
   index-vertices, four officers 2,856 -> 1,736. Their records stay as
   they are: the search for equal ones finds about one in a hundred there
   and makes a packet three times as dear. 0 sends plain lists again. */
#ifndef JGR_ACTOR_STRIPS
#define JGR_ACTOR_STRIPS 1
#endif
static unsigned grouped_draws,weighted_vertices,max_weights;
void chars_group_profile(unsigned out[3])
{out[0]=grouped_draws;out[1]=weighted_vertices;out[2]=max_weights;grouped_draws=weighted_vertices=max_weights=0;}
void chars_bone_profile(unsigned out[2])
{out[0]=bone_uploads;out[1]=bone_reused;bone_uploads=bone_reused=0;}
#include "char_final_ge_normal.inc"
#if CHAR_GE_SKINNING
#include "char_ped_packets.inc"
#endif
static int ped_transform_packet(unsigned char **,unsigned,unsigned,unsigned,const unsigned *,float [][16]);
static void ped_transform_draw_profile(unsigned,unsigned,unsigned);
#if CHAR_GE_SKINNING
/* A tinted copy can share the existing packet arena when unused pages and
   metadata are available. Pinned pages belong to earlier GE submissions
   and cannot be repainted even when the same character is drawn twice. */
static unsigned char *tinted_packet_vertices(const Chars *c,const JgcBatch *b,const GePacket *source,
        int reusable,unsigned nvert,unsigned count,const unsigned char *vertices)
{
    unsigned weight_bytes=(count+3)&~3u,stride=weight_bytes+sizeof(DrawVert);
    unsigned bytes=nvert*stride;
    GePacket *slot=NULL;
    unsigned char *out=NULL;
    int repaint=0;
    if(reusable && source && source->bank==c && source->pages) {
        slot=packet_slot_type(c,b,source->nbones,!!source->end,1,GE_PACKET_TINT);
        if(slot && slot->bank) {
            if(!ge_packet_pinned[slot->page] && slot->tint_source==vertices &&
               slot->nvert==nvert && slot->count==count && slot->end==source->end) {
                out=slot->vertices;
                memset(ge_packet_pinned+slot->page,1,slot->pages);
                repaint=1;
            } else slot=NULL;
        } else if(slot) {
            /* Opportunistic admission only at the allocator cursor. Leave
               resident draws and the Final vertex cache in place. */
            unsigned needed=(bytes+255u)/256u,page=0,pages=0;
            unsigned at=ge_packet_cursor;
            if(needed<=GE_PACKET_PAGES-at) {
                unsigned i=0;
                while(i<needed && !ge_packet_pinned[at+i] && !packet_page_owner(at+i))i++;
                if(i==needed)out=packet_memory(bytes,&page,&pages,slot);
            }
            if(out)*slot=(GePacket){.bank=c,.batch=b,.vertices=out,.nbones=source->nbones,
                .flags=GE_PACKET_PED|GE_PACKET_TINT,.page=page,.pages=pages,.end=source->end,
                .tint_source=vertices,.nvert=nvert,.count=count};
        }
    }
    int persistent=out!=NULL;
    if(!out)out=sceGuGetMemory(bytes);
    if(repaint) {
        for(unsigned i=0;i<nvert;i++) {
            const DrawVert *base=(const DrawVert *)(vertices+i*stride+weight_bytes);
            DrawVert *v=(DrawVert *)(out+i*stride+weight_bytes);
            v->color=recovery_colour(base->color);
        }
    } else {
        /* The fallback is the same immutable geometry. Write every word
           once without reading from the uncached GE list. */
        const unsigned *src=(const unsigned *)vertices;
        unsigned *dst=(unsigned *)out;
        for(unsigned i=0;i<nvert;i++) {
            *dst++=*src++;                           /* four bone weights */
            if(weight_bytes==8)*dst++=*src++;
            *dst++=*src++; *dst++=*src++;            /* UV */
            *dst++=recovery_colour(*src++);
            *dst++=*src++; *dst++=*src++; *dst++=*src++; /* XYZ */
        }
    }
#ifdef __PSP__
    if(persistent)sceKernelDcacheWritebackRange(out,(bytes+63u)&~63u);
#else
    (void)persistent;
#endif
    return out;
}
#endif
#include "grind_body_ge.inc"
static int draw_ge_skin_range(Chars *c,const JgcChar *ch,const JgcBatch *b,float mats[][16],GePalette *palette,unsigned limit,unsigned *next,unsigned *hint,GePacket *capture)
{
#if CHAR_GE_SKINNING
#if JGR_FINAL_GE_NORMAL
    if(!capture && !limit && final_ge_normal_draw(c,ch,b,mats,palette))return 1;
#endif
    if(!capture && !limit && grind_body_draw(c,ch,b,mats,palette))return 1;
    int final_unlit=final_indexed_ge_unlit(c,b);
    if(c->vert_stride<28 || !b->n_vert || background_planes || material_planes ||
       hud_reciprocal_scale!=1.f || hud_depth_shift!=0.f || (b->flags&2048) ||
       (c->vert_stride==40 && (hud_normal_light ||
          (!(b->flags&8) && ((b->flags>>12)&3) && (source_lighting_enabled || scene_light[0]) && !final_unlit))) ||
       (source_lighting_enabled && batch_lighting(c,b) && !(b->flags&8)))return 0;
    unsigned started=render_clock();
    unsigned bones[8],count=0;unsigned char *vertices;
    unsigned first=(unsigned)(b-c->batch),end=first+1,nvert=b->n_vert,nidx=b->n_idx;
    const unsigned short *indices=chars_batch_indices(c,b);
    int grouped=limit>first+1;
    int player_compact=player_mesh_scope && player_mesh_enabled;
    int actor_runs=JGR_ACTOR_STRIPS && !capture && !ped_packet_scope && !player_mesh_scope;
    int compact=!capture && ((ped_packet_scope && ped_packet_enabled) || player_compact || actor_runs);
    unsigned flags=(compact ? GE_PACKET_PED:0)|(final_unlit ? GE_PACKET_FINAL_UNLIT:0),source_nvert=nvert,source_nidx=nidx;
    /* Local owners/UVs/colours are immutable for the bank's lifetime.
       Persistent pages survive list reuse; fallback list allocations do
       not. Bone slots retain only THIS actor's current pose; a new actor
       always starts with an empty palette cache. */
    GePacket *cached=packet_slot(c,b,ch->nbones,grouped,compact);
    if(cached && !(cached->flags&(GE_PACKET_FINAL|GE_PACKET_FINAL_NORMAL|GE_PACKET_FINAL_CEL|GE_PACKET_ACTOR_INDICES|GE_PACKET_TINT|GE_PACKET_GRIND_BODY)) && cached->bank==c && cached->batch==b && cached->nbones==ch->nbones && !!cached->end==grouped && !!(cached->flags&GE_PACKET_PED)==compact && !!(cached->flags&GE_PACKET_FINAL_UNLIT)==final_unlit) {
        count=cached->count;vertices=cached->vertices;
        if(grouped)end=cached->end;
        nvert=cached->nvert;nidx=cached->nidx;indices=cached->indices;flags=cached->flags;
        source_nvert=cached->source_nvert;source_nidx=cached->source_nidx;
        for(unsigned i=0;i<count;i++)bones[i]=cached->bones[i];
        if(cached->pages)memset(ge_packet_pinned+cached->page,1,cached->pages);
        packet_reused++;
        if(ped_packet_scope)PED_PACKET_ADD(reused,1);
    } else {
    int map[CHAR_RENDER_MAX_BONES];
    for(unsigned i=0;i<ch->nbones;i++)map[i]=-1;
    /* The ordinary draw order is all outlines, then all bodies. Only
       adjacent submissions with identical material flags may coalesce.
       Opposite-pass batches are not submissions in this pass. */
    unsigned merged=0;nvert=nidx=0;
    for(unsigned at=first;at<(grouped ? limit:first+1);at++) {
        const JgcBatch *part=c->batch+at;
        if((part->flags&8)!=(b->flags&8))continue;
        if(part->flags!=b->flags || part->tex!=b->tex ||
           nvert+part->n_vert>65535 || nidx+part->n_idx>65535 ||
           (final_unlit && !final_indexed_ge_unlit(c,part)))break;
        unsigned previous=count;
        const unsigned char *source=chars_batch_vertices(c,part);
        int fits=1;
        for(unsigned i=0;i<part->n_vert;i++) {
            const SkinVert *v=(const SkinVert *)(source+i*c->vert_stride);
            plan_profile.group_vertices++;
            unsigned bone=v->bone<ch->nbones ? v->bone:0;
            if(map[bone]<0) {
                if(count==(grouped ? CHAR_GE_GROUP_BONES:8)){fits=0;break;}
                map[bone]=(int)count;bones[count++]=bone;
            }
        }
        if(!fits){while(count>previous)map[bones[--count]]=-1;break;}
        nvert+=part->n_vert;nidx+=part->n_idx;end=at+1;merged++;
    }
    if(!merged || (grouped && merged<2)){if(hint)*hint=first+1;packet_us+=render_clock()-started;return 0;}
    source_nvert=nvert;source_nidx=nidx;
    /* GE unsigned-byte weights are normalized by 128. UVs need float
       alignment after the weight bytes; zero padding is not another weight. */
    unsigned weight_bytes=(count+3)&~3u,stride=weight_bytes+sizeof(DrawVert);
    unsigned page=0,pages=0,vertex_bytes=nvert*stride,bytes=vertex_bytes+(grouped || compact ? nidx*2:0);
    vertices=cached ? packet_memory(bytes,&page,&pages,cached):NULL;
    if(!vertices)vertices=sceGuGetMemory(bytes);
    unsigned vo=0,io=0;
    unsigned short *joined=grouped || compact ? (unsigned short *)(vertices+vertex_bytes):NULL;
    for(unsigned at=first;at<end;at++) {
        const JgcBatch *part=c->batch+at;if((part->flags&8)!=(b->flags&8))continue;
        const unsigned char *source=chars_batch_vertices(c,part);
        for(unsigned i=0;i<part->n_vert;i++) {
            const SkinVert *v=(const SkinVert *)(source+i*c->vert_stride);
            unsigned bone=v->bone<ch->nbones ? v->bone:0;
            unsigned char *dst=vertices+(vo+i)*stride;
            unsigned slot=(unsigned)map[bone],weight=128u<<((slot&3)*8);
            unsigned *weights=(unsigned *)dst;
            weights[0]=slot<4 ? weight:0;
            if(weight_bytes==8)weights[1]=slot>=4 ? weight:0;
            DrawVert *out=(DrawVert *)(dst+weight_bytes);
            out->u=v->u;out->v=v->v;out->color=v->color;
            out->x=v->x;out->y=v->y;out->z=v->z;
        }
        if(joined){const unsigned short *src=chars_batch_indices(c,part);
            for(unsigned i=0;i<part->n_idx;i++)joined[io+i]=src[i]+vo;}
        vo+=part->n_vert;io+=part->n_idx;
    }
    if(compact) {
        int strip=actor_runs ? 0:compact_ped_packet(vertices,stride,joined,&nvert,&nidx);
        unsigned short *packed=(unsigned short *)(vertices+nvert*stride);
        unsigned width=nvert<=256 ? 1u:2u,index_bytes=0;
        if(!strip && (player_compact || actor_runs))
            index_bytes=char_packet_runs((unsigned char *)packed,joined,nidx,width,
                                         bytes-nvert*stride,&nidx);
        if(index_bytes)flags|=GE_PACKET_RUNS;
        else {
            if(strip)flags|=GE_PACKET_STRIP;
            if(width==1){
                unsigned char *out=(unsigned char *)packed;
                for(unsigned i=0;i<nidx;i++)out[i]=(unsigned char)joined[i];
            } else memmove(packed,joined,nidx*2u);
            index_bytes=nidx*width;
        }
        bytes=nvert*stride+index_bytes;
        joined=packed;
        trim_ped_packet(page,&pages,bytes);
    }
    if(joined)indices=joined;
#ifdef __PSP__
    /* Persistent storage is cached CPU memory, unlike sceGuGetMemory.
       Publish the completed packet before any draw can reference it. */
    if(pages)sceKernelDcacheWritebackRange(vertices,(bytes+63)&~63u);
#endif
    if(cached) {
        if(player_compact) {
            /* The allocator may reuse the same address for a new packet.
               A base rebuild always invalidates its previous tinted copy,
               including any earlier lighting or grouping configuration.
               In-flight draws still own their independently pinned pages. */
            GePacket *tint=packet_slot_type(c,b,ch->nbones,grouped,1,GE_PACKET_TINT);
            if(tint && tint->bank)tint->bank=NULL;
        }
        cached->bank=c;cached->batch=b;cached->nbones=ch->nbones;
        cached->count=count;cached->flags=flags;cached->vertices=vertices;
        cached->page=page;cached->pages=pages;
        cached->end=grouped ? end:0;cached->nvert=nvert;cached->nidx=nidx;cached->indices=indices;
        cached->source_nvert=source_nvert;cached->source_nidx=source_nidx;
        for(unsigned i=0;i<count;i++)cached->bones[i]=bones[i];
    }
    packet_prepared++;packet_vertices+=nvert;
    if(player_compact)player_mesh_work[3]++;
    if(ped_packet_scope)PED_PACKET_ADD(built,1);
    }
    if(capture) {
        *capture=(GePacket){.vertices=vertices,.indices=indices,.count=count,.flags=flags,
            .nvert=nvert,.nidx=nidx,.source_nvert=source_nvert,.source_nidx=source_nidx};
        for(unsigned i=0;i<count;i++)capture->bones[i]=bones[i];
        if(next)*next=end;
        if(hint)*hint=end;
        packet_us+=render_clock()-started;return 1;
    }
    /* Other skaters and earlier GE submissions may share the base packet. */
    if(recovery_active)
        vertices=tinted_packet_vertices(c,b,cached,player_compact && !ped_transform_active,nvert,count,vertices);
    packet_us+=render_clock()-started;
    int transformed=ped_transform_active && ped_transform_packet(&vertices,count,nvert,source_nvert,bones,mats);
    if(palette->transformed!=(unsigned)transformed){palette->valid=0;palette->transformed=(unsigned)transformed;}
    unsigned transform_submit_started=transformed ? render_clock():0;
    for(unsigned i=0;i<count;i++) {
        if((palette->valid&(1u<<i)) && palette->bone[i]==bones[i]){bone_reused++;continue;}
        palette->valid|=1u<<i;palette->bone[i]=bones[i];bone_uploads++;
        ge_submit_bone(i,transformed ? ped_identity:mats[bones[i]]);
    }
    unsigned format=VFMT|GU_WEIGHT_8BIT|GU_WEIGHTS(count);
    if(compact && nvert<=256)format=(format&~GU_INDEX_16BIT)|GU_INDEX_8BIT;
    if(compact && (flags&GE_PACKET_RUNS)) {
        unsigned width=nvert<=256 ? 1u:2u;
        const GeIndexRuns *runs=(const void *)((const unsigned char *)indices+((nidx*width+3u)&~3u));
        ge_submit_runs(format,runs,indices,vertices,width);
    } else ge_submit_draw(flags&GE_PACKET_STRIP ? GU_TRIANGLE_STRIP:GU_TRIANGLES,format,nidx,indices,vertices);
    if(player_mesh_scope){player_mesh_work[0]++;player_mesh_work[1]+=source_nidx;player_mesh_work[2]+=nidx;}
    c->drawn_tris+=source_nidx/3;ge_skin_batches++;ge_skin_vertices+=nvert;
    if(transformed)ped_transform_draw_profile(nidx,source_nidx/3,render_clock()-transform_submit_started);
    grouped_draws+=grouped;weighted_vertices+=nvert*count;if(count>max_weights)max_weights=count;
    if(ped_packet_scope) {
        PED_PACKET_ADD(draws,1);PED_PACKET_ADD(strip_draws,!!(flags&GE_PACKET_STRIP));
        PED_PACKET_ADD(source_vertices,source_nvert);PED_PACKET_ADD(vertices,nvert);
        PED_PACKET_ADD(source_indices,source_nidx);PED_PACKET_ADD(indices,nidx);
        PED_PACKET_ADD(triangles,source_nidx/3);PED_PACKET_ADD(fallbacks,compact && !(flags&GE_PACKET_STRIP));
    }
    if(next)*next=end;
    if(hint)*hint=end;
    return 1;
#else
    (void)c;(void)ch;(void)b;(void)mats;(void)palette;(void)limit;(void)next;(void)hint;(void)capture;return 0;
#endif
}
static int draw_ge_skin(Chars *c,const JgcChar *ch,const JgcBatch *b,float mats[][16],GePalette *palette)
{return draw_ge_skin_range(c,ch,b,mats,palette,0,NULL,NULL,NULL);}
/* Loaded/fragmented banks keep the source hierarchy and batches immutable.
   A group is only a cached GE packet; CPU lighting/clipping still sees each
   original batch. Reject unusual non-contiguous hierarchy ranges. */
static unsigned ge_group_limit(const Chars *c,const JgcChar *ch)
{
#if CHAR_GE_SKINNING && !defined(JGR_CHAR_GROUP_REFERENCE)
    if(c->vert_stride<28 || !ch->nbones)return 0;
    unsigned end=0;int found=0;
    for(unsigned i=0;i<ch->nbones;i++) {
        const JgcBone *bone=c->bones+ch->bone0+i;
        if(!bone->nbatch)continue;
        if(found && bone->batch0!=end)return 0;
        if(bone->batch0>c->h->n_batches || bone->nbatch>c->h->n_batches-bone->batch0)return 0;
        end=bone->batch0+bone->nbatch;found=1;
    }
    return end;
#else
    (void)c;(void)ch;return 0;
#endif
}
/* Keep clipped material/background polygons in ordered packets. Positions
   and UVs stay in world space; interpolation and depth/blend state remain
   unchanged. One VFPU scope covers this material batch, including sky. */
static unsigned draw_clipped_material(const DrawVert *v,const unsigned short *idx,unsigned count,
                                     const float planes[6][4],unsigned clip_mask)
{
    DrawVert packet[192];unsigned used=0,total=0;
    unsigned vectors=0,stamp=vfpu_profile_clip_begin();
#if CLIP_MATH_VFPU
    RenderMathState state;render_math_begin(&state);
#endif
    for(unsigned j=0;j+2<count;j+=3) {
        JgsVert tri[3],out[27];
        for(unsigned k=0;k<3;k++)memcpy(tri+k,v+(idx ? idx[j+k]:j+k),sizeof *tri);
        unsigned n=skyclip_triangle_masked_inner(tri,planes,clip_mask,out,&vectors);
        if(used+n>192) {
            ge_submit_draw(GU_TRIANGLES,VFMT&~GU_INDEX_16BIT,used,NULL,publish_vertices(packet,used));
            total+=used;used=0;
        }
        memcpy(packet+used,out,n*sizeof *out);used+=n;
    }
    if(used)ge_submit_draw(GU_TRIANGLES,VFMT&~GU_INDEX_16BIT,used,NULL,publish_vertices(packet,used));
#if CLIP_MATH_VFPU
    render_math_end(&state);
#endif
    vfpu_profile_clip_end(stamp,vectors);
    return (total+used)/3;
}
/* The CPU fallback follows the same primitive order as a completed ME
   job. Keep one original index run between clipped polygons and drop
   faces wholly outside the viewport before considering the wider guard. */
static unsigned char clip_codes[4096];
static unsigned draw_sky_material(const DrawVert *v,const unsigned short *idx,unsigned count,unsigned nvert,unsigned flags,
                                  const float planes[6][4])
{
    if(!idx || !nvert || nvert>sizeof clip_codes || count>8192u)return draw_clipped_material(v,idx,count,planes,63);
    for(unsigned i=0;i<nvert;i++)clip_codes[i]=(unsigned char)skyclip_vertex_code((const JgsVert *)(v+i),planes);
    unsigned short *inside=sceGuGetMemory(count*sizeof *inside);
    unsigned written=0,start=0,used=0,total=0,vectors=0,stamp=vfpu_profile_clip_begin();
    const DrawVert *resident=NULL;DrawVert packet[192];
#if CLIP_MATH_VFPU
    RenderMathState state;render_math_begin(&state);
#endif
    for(unsigned j=0;j+2<count;j+=3){
        unsigned a=idx[j],b=idx[j+1],c=idx[j+2];
        if(a>=nvert || b>=nvert || c>=nvert)continue;
        unsigned ca=clip_codes[a],cb=clip_codes[b],cc=clip_codes[c],any=ca|cb|cc;
        if((ca&cb&cc&63u) || (any&64u))continue;
        const JgsVert *src=(const JgsVert *)v;
        if(!skyclip_needs_cut(any,flags,src+a,src+b,src+c)){
            if(used){
                ge_submit_draw(GU_TRIANGLES,VFMT&~GU_INDEX_16BIT,used,NULL,publish_vertices(packet,used));
                total+=used;used=0;
            }
            inside[written++]=a;inside[written++]=b;inside[written++]=c;continue;
        }
        JgsVert tri[3]={src[a],src[b],src[c]},out[27];
        unsigned n=skyclip_triangle_masked_inner(tri,planes,any,out,&vectors);
        if(!n)continue;
        if(written>start){
            if(!resident)resident=v==cached_skin_vertices ? publish_vertices(v,nvert):v;
            ge_submit_draw(GU_TRIANGLES,VFMT,written-start,inside+start,resident);start=written;
        }
        if(used+n>192){
            ge_submit_draw(GU_TRIANGLES,VFMT&~GU_INDEX_16BIT,used,NULL,publish_vertices(packet,used));
            total+=used;used=0;
        }
        memcpy(packet+used,out,n*sizeof *out);used+=n;
    }
    if(written>start){
        if(!resident)resident=v==cached_skin_vertices ? publish_vertices(v,nvert):v;
        ge_submit_draw(GU_TRIANGLES,VFMT,written-start,inside+start,resident);
    }
    if(used)ge_submit_draw(GU_TRIANGLES,VFMT&~GU_INDEX_16BIT,used,NULL,publish_vertices(packet,used));
#if CLIP_MATH_VFPU
    render_math_end(&state);
#endif
    vfpu_profile_clip_end(stamp,vectors);return (total+used+written)/3;
}
static unsigned final_floor_scalar_code(const DrawVert *v)
{
    if(!isfinite(v->x) || !isfinite(v->y) || !isfinite(v->z))return 63;
    unsigned code=0;
    for(unsigned p=0;p<6;p++) {
        const float *q=final_floor_guard[p];
        if(q[0]*v->x+q[1]*v->y+q[2]*v->z+q[3]<0.f)code|=1u<<p;
    }
    return code;
}
static void final_floor_safe_run(const DrawVert *v,const unsigned short *idx,unsigned first,
                                unsigned count,unsigned vertices,const DrawVert **resident)
{
    if(idx) {
        if(!*resident)*resident=v==cached_skin_vertices ? publish_vertices(v,vertices):v;
        ge_submit_draw(GU_TRIANGLES,VFMT,count,idx+first,*resident);
    } else ge_submit_draw(GU_TRIANGLES,VFMT&~GU_INDEX_16BIT,count,NULL,publish_vertices(v+first,count));
}
static inline void final_floor_math_open(RenderMathScope *scope)
{
#if CLIP_MATH_VFPU || defined(JGR_TEST_FINAL_FLOOR_SCOPE)
    if(!render_math_scope_active(scope))render_math_scope_begin(scope);
#else
    (void)scope;
#endif
}
/* Bounds may cross a guard plane while most of a floor remains safe.
   Keep safe indexed runs, and publish only clipped unsafe polygons. All
   clipped storage is frame-owned; the code scratch is never submitted. */
static unsigned draw_floor_material(const DrawVert *v,const unsigned short *idx,unsigned count,unsigned vertices)
{
    if(!count)return 0;
    RenderMathScope math;math.active=0;
    unsigned vectors=0,stamp=0,profile_active=0;
    if(vertices<=CHAR_CPU_SKIN_VERTICES) {
        final_floor_math_open(&math);
#if CLIP_MATH_VFPU
        /* Keep the VFPU inline-asm operand register-based. A folded global
           symbol would produce an invalid "16 + %lo(symbol)" address. */
        const ClipMathPlanes *packed=&final_floor_packed;
        __asm__ volatile("" : "+r"(packed));clip_math_load(packed);
#endif
        for(unsigned i=0;i<vertices;i++)final_floor_codes[i]=
            (!isfinite(v[i].x) || !isfinite(v[i].y) || !isfinite(v[i].z)) ? 63:
            clip_math_point_code(&final_floor_packed,&v[i].x,63);
    }
    DrawVert packet[192];unsigned used=0,total=0,first=0,run=0;
    const DrawVert *resident=NULL;
    for(unsigned j=0;j+2<count;j+=3) {
        unsigned indices[3],any=0,all=63;
        for(unsigned k=0;k<3;k++) {
            unsigned at=idx ? idx[j+k]:j+k;indices[k]=at;
            unsigned code=vertices<=CHAR_CPU_SKIN_VERTICES ? final_floor_codes[at]:final_floor_scalar_code(v+at);
            any|=code;all&=code;
        }
        final_clip_profile.tested_triangles++;
        if(!any) {
            if(used){render_math_scope_end(&math);ge_submit_draw(GU_TRIANGLES,VFMT&~GU_INDEX_16BIT,used,NULL,publish_vertices(packet,used));total+=used;used=0;}
            if(!run)first=j;
            run+=3;continue;
        }
        if(run){render_math_scope_end(&math);final_floor_safe_run(v,idx,first,run,vertices,&resident);total+=run;run=0;}
        final_clip_profile.clipped_triangles++;
        if(all)continue;
        JgsVert tri[3],out[27];for(unsigned k=0;k<3;k++)memcpy(tri+k,v+indices[k],sizeof *tri);
        if(!profile_active){stamp=vfpu_profile_clip_begin();profile_active=1;}
        final_floor_math_open(&math);
        unsigned n=(unsigned)skyclip_triangle_inner(tri,final_floor_view,out,&vectors);
        if(used+n>192) {render_math_scope_end(&math);ge_submit_draw(GU_TRIANGLES,VFMT&~GU_INDEX_16BIT,used,NULL,publish_vertices(packet,used));total+=used;used=0;}
        memcpy(packet+used,out,n*sizeof *out);used+=n;
    }
    render_math_scope_end(&math);
    if(run){final_floor_safe_run(v,idx,first,run,vertices,&resident);total+=run;}
    if(used){ge_submit_draw(GU_TRIANGLES,VFMT&~GU_INDEX_16BIT,used,NULL,publish_vertices(packet,used));total+=used;}
    if(profile_active)vfpu_profile_clip_end(stamp,vectors);
    final_clip_profile.output_triangles+=total/3;return total/3;
}
#include "char_material_clip.inc"
static unsigned draw_selected_material(const DrawVert *v,const unsigned short *idx,unsigned count,
                                      unsigned vertices,const float planes[6][4],unsigned mask)
{
    if(planes==final_floor_view)return draw_floor_material(v,idx,count,vertices);
    unsigned started=prop_work_clock();
    unsigned triangles=draw_classified_material(v,idx,count,vertices,planes,mask);
    return prop_work_clip_end(started,count,triangles);
}
typedef struct {float depth;unsigned triangle;} MaterialDepth;
static int material_depth_compare(const void *a,const void *b)
{
    const MaterialDepth *x=a,*y=b;
    if(x->depth!=y->depth)return x->depth>y->depth ? -1:1;
    return (x->triangle>y->triangle)-(x->triangle<y->triangle);
}
static const unsigned short *material_depth_indices(const DrawVert *v,const unsigned short *indices,unsigned count)
{
    /* PVR sorts translucent faces; the GE uses submission order. Sort the
       posed faces of small two-sided doors, including reflected/open leaves.
       Eye position is a constant offset and does not affect this ordering. */
    unsigned triangles=count/3;
    MaterialDepth *depth=sceGuGetMemory(triangles*sizeof *depth);
    unsigned short *ordered=sceGuGetMemory(count*sizeof *ordered);
    for(unsigned t=0;t<triangles;t++){
        float sum[3]={0,0,0};
        for(unsigned k=0;k<3;k++){
            const DrawVert *p=v+indices[t*3+k];sum[0]+=p->x;sum[1]+=p->y;sum[2]+=p->z;
        }
        depth[t]=(MaterialDepth){sum[0]*material_sort_forward[0]+sum[1]*material_sort_forward[1]+sum[2]*material_sort_forward[2],t};
    }
    qsort(depth,triangles,sizeof *depth,material_depth_compare);
    for(unsigned t=0;t<triangles;t++)memcpy(ordered+t*3,indices+depth[t].triangle*3,3*sizeof *ordered);
    return ordered;
}
#ifdef JGR_CEL_MIXED_REFERENCE
static int cel_mixed_enabled;
#else
static int cel_mixed_enabled=1;
#endif
#ifdef JGR_CEL_SHARED_REFERENCE
static int cel_shared_cut_enabled;
#else
static int cel_shared_cut_enabled=1;
#endif
/* A finite mixed-sign triangle crosses exactly two directed edges. The
   reference visits those same edges once for each side, computing identical
   positions/UVs twice. Compute each once, retain the two side colours, and
   reference the already-shaded original vertices for the remaining corners.
   The two polygons use the reference's exact order and triangulation. */
#include "source_cel_shared.h"
#ifndef JGR_FINAL_CEL_VFPU_EMIT
#define JGR_FINAL_CEL_VFPU_EMIT 0
#endif
#if JGR_FINAL_CEL_VFPU_EMIT
static int final_cel_vfpu_emit_enabled=1;
#endif
void chars_final_cel_vfpu_mode(int enabled)
{
#if JGR_FINAL_CEL_VFPU_EMIT
    final_cel_vfpu_emit_enabled=(unsigned)enabled<=2u ? enabled:0;
#else
    (void)enabled;
#endif
}
#ifndef JGR_CEL_DIRECT_INDEXED
#define JGR_CEL_DIRECT_INDEXED 1
#endif
static unsigned cel_shared_triangle(const DrawVert tri[3],const float shade[3],const unsigned short original[3],
    DrawVert boundary[4],unsigned short ordered[9],unsigned first,const float rgb[2][3],SourceCelPalette *colors)
{
    return source_cel_shared_triangle(tri,shade,original,boundary,ordered,first,rgb,
        recovery_active ? recovery_offset:NULL,colors);
}
/* Final and the garage can alternate between cut and uncut triangles many
   times in a single material. Keep the original vertices, append the cel
   boundary vertices and draw both in source order with one index stream. */
static int draw_cel_mixed(Chars *c,const JgcBatch *b,DrawVert *v,const unsigned short *indices,
                          const float rgb[2][3],SourceCelPalette *colors)
{
    if(!cel_mixed_enabled || (!source_lighting_enabled && gfx_room_list_active!=GFX_LIST_GARAGE) ||
       v!=cached_skin_vertices || !b->n_idx)return 0;
    unsigned cuts=0,old_draws=0,used=0;int uncut_run=0;
    for(unsigned j=0;j<b->n_idx;j+=3) {
        int side=cel_values[indices[j]]>0;
        int cut=side!=(cel_values[indices[j+1]]>0) || side!=(cel_values[indices[j+2]]>0);
        if(!cut) {
            if(used){old_draws++;used=0;}
            uncut_run=1;continue;
        }
        if(uncut_run){old_draws++;uncut_run=0;}
        if(used+9>192){old_draws++;used=0;}
        used+=9;cuts++;
    }
    old_draws+=!!used+!!uncut_run;
    unsigned nvertices=b->n_vert+cuts*(cel_shared_cut_enabled ? 4u:9u),nindices=b->n_idx+cuts*6u;
    unsigned vertex_bytes=nvertices*sizeof *v,index_bytes=(nindices*2u+15u)&~15u;
    /* Each old draw used at least four GE words, the new indexed draw six.
       Shared cuts also replace nine expanded vertices with four boundary
       vertices. Credit that real 120-byte saving per cut before charging
       the 16 KiB net-extra budget. Without this credit, memory-saving
       packets unnecessarily fall back to repeated cuts and tiny draws.
       Both paths publish the same source prefix; omitted old allocation
       padding is additional slack, not part of the saving claimed here. */
    unsigned saved_commands=old_draws>=2 ? old_draws*16u-24u:0;
    unsigned saved_vertices=cel_shared_cut_enabled ? cuts*5u*sizeof *v:0;
    unsigned saved=saved_commands+saved_vertices;
    unsigned extra=index_bytes+32u>saved ? index_bytes+32u-saved:0;
    if(old_draws<4 || nvertices>65535u || nindices>65535u ||
       extra>16u*1024u-cel_mixed_frame_bytes || vertex_bytes+index_bytes>64u*1024u)return 0;
#if defined(__PSP__) || defined(JGR_TEST_CEL_LIST)
    if(vertex_bytes+index_bytes+128u+64u*1024u>gfx_list_available())return 0;
#endif
    /* Resolve the same boundary values in the same order before allocating.
       Finite mixed signs produce exactly nine vertices, including source
       zero-edge degenerates. Unusual inputs retain the reference emitter. */
#if JGR_FINAL_CEL_RESOLVED_PREPASS
    int resolved_prepass=final_cel_resolved_prepass_enabled && cel_prepared_all_resolved &&
        cel_source.bank==c && cel_source.batch==b;
#ifdef JGR_TEST_CEL_RESOLVED_PREPASS
    if(resolved_prepass){cel_prepass_skipped_batches++;cel_prepass_skipped_cuts+=cuts;}
#endif
    if(!resolved_prepass)
#endif
    for(unsigned j=0;j<b->n_idx;j+=3) {
        int side=cel_values[indices[j]]>0;
        if(side==(cel_values[indices[j+1]]>0) && side==(cel_values[indices[j+2]]>0))continue;
        for(unsigned k=0;k<3;k++) {
#ifdef JGR_TEST_CEL_RESOLVED_PREPASS
            cel_prepass_checked_corners++;
#endif
            unsigned at=indices[j+k];int sign=cel_values[at]>0;
            float value=cel_boundary_value(at);
            if(!isfinite(value) || (value>0)!=sign)return 0;
        }
    }
    /* One allocation owns both streams until the existing frame fence.
       The prefix is padded to align its 16-bit index stream without a
       second allocation or mutable cached GPU data. */
    unsigned aligned_vertices=(vertex_bytes+15u)&~15u;
    unsigned char *memory=sceGuGetMemory(aligned_vertices+index_bytes);
    if(!memory)return 0;
    DrawVert *resident=(DrawVert *)memory;
    unsigned short *ordered=(unsigned short *)(memory+aligned_vertices);
#if JGR_FINAL_CEL_VFPU_EMIT
    SourceCelVfpuScope cel_math;cel_math.active=0;
    int vector_scope=JGR_CEL_DIRECT_INDEXED && final_cel_vfpu_emit_enabled && cel_shared_cut_enabled &&
        c->indexed_prepare && !c->lighting && !recovery_active && !scene_light[0] && !scene_light[1];
    int vector_emit=vector_scope && final_cel_vfpu_emit_enabled==1;
    if(vector_scope) {
        source_cel_vfpu_begin(&cel_math);
        source_cel_vfpu_copy(resident,v,b->n_vert*sizeof *v);
    } else
#endif
    for(unsigned i=0;i<b->n_vert*sizeof *v/4u;i++) {
        unsigned word;memcpy(&word,(const unsigned char *)v+4*i,4);((unsigned *)resident)[i]=word;
    }
    unsigned next=b->n_vert,out=0;
    const unsigned char *source=chars_batch_vertices(c,b);
    for(unsigned j=0;j<b->n_idx;j+=3) {
        int side=cel_values[indices[j]]>0;
        if(side==(cel_values[indices[j+1]]>0) && side==(cel_values[indices[j+2]]>0)) {
            for(unsigned k=0;k<3;k++)ordered[out++]=indices[j+k];
            continue;
        }
#if JGR_CEL_DIRECT_INDEXED
        if(cel_shared_cut_enabled) {
            unsigned mask=(cel_values[indices[j]]>0)|((cel_values[indices[j+1]]>0)<<1)|((cel_values[indices[j+2]]>0)<<2);
            unsigned at0=indices[j+source_cel_shared_edge0(mask)],at1=indices[j+source_cel_shared_edge1(mask)];
            const SkinVert *src0=(const SkinVert *)(source+at0*c->vert_stride),*src1=(const SkinVert *)(source+at1*c->vert_stride);
            const PlayerLightVertex *retained=batch_lighting(c,b);
            unsigned material0=retained ? retained[at0].material:src0->color;
            unsigned material1=retained ? retained[at1].material:src1->color;
            material0=(v[at0].color&0xff000000u)|(material0&0xffffffu);
            material1=(v[at1].color&0xff000000u)|(material1&0xffffffu);
#if JGR_FINAL_CEL_VFPU_EMIT
            if(vector_emit)next+=source_cel_shared_indexed_vfpu(v,cel_values,indices+j,mask,material0,material1,resident+next,ordered+out,next,rgb,NULL,colors);
            else
#endif
                next+=source_cel_shared_indexed(v,cel_values,indices+j,mask,material0,material1,resident+next,ordered+out,next,
                    rgb,recovery_active ? recovery_offset:NULL,colors);
            out+=9;continue;
        }
#endif
        DrawVert tri[3];float values[3];
        for(unsigned k=0;k<3;k++) {
            unsigned at=indices[j+k];tri[k]=v[at];values[k]=cel_values[at];
            const SkinVert *src=(const SkinVert *)(source+at*c->vert_stride);
            const PlayerLightVertex *retained=batch_lighting(c,b);
            unsigned material=retained ? retained[at].material:src->color;
            tri[k].color=(tri[k].color&0xff000000u)|(material&0xffffffu);
        }
        if(cel_shared_cut_enabled) {
            next+=cel_shared_triangle(tri,values,indices+j,resident+next,ordered+out,next,rgb,colors);out+=9;
        } else {
            unsigned count=source_cel_triangle_cached(tri,values,resident+next,rgb,recovery_active ? recovery_offset:NULL,colors);
            for(unsigned k=0;k<count;k++)ordered[out++]=(unsigned short)(next++);
        }
    }
#if JGR_FINAL_CEL_VFPU_EMIT
    source_cel_vfpu_end(&cel_math);
#endif
    final_cel_packet_capture(c,b,resident,ordered,next,out,cuts);
    ge_submit_draw(GU_TRIANGLES,VFMT,out,ordered,resident);c->drawn_tris+=out/3;
    cel_cut_triangles+=cuts;cel_mixed_batches++;cel_mixed_saved_draws+=old_draws-1u;
    cel_mixed_frame_bytes+=extra;cel_mixed_extra_bytes+=extra;
    if(cel_shared_cut_enabled)cel_shared_cut_triangles+=cuts;
    return 1;
}
static void draw_skin(Chars *c,const JgcBatch *b,DrawVert *v,const unsigned short *indices)
{
    if(background_planes) {
        c->drawn_tris+=draw_sky_material(v,indices,b->n_idx,b->n_vert,b->flags,background_planes);
        return;
    }
    if(!cel_values) {
        if(material_planes) {
            c->drawn_tris+=draw_selected_material(v,indices,b->n_idx,b->n_vert,material_planes,material_clip_mask);return;
        }
        if(v==cached_skin_vertices)v=publish_vertices(v,b->n_vert);
        ge_submit_draw(GU_TRIANGLES,VFMT,b->n_idx,indices,v);c->drawn_tris+=b->n_idx/3;return;
    }
    /* Small batches bound the largest GU allocation; all storage remains
       resident until this display list has completed. */
    float rgb[2][3]={{254.f/255.f,180.f/255.f,85.f/255.f},{0,112.f/255.f,173.f/255.f}};
    if(scene_light[1])for(int side=0;side<2;side++)for(int j=0;j<3;j++)rgb[side][j]=((scene_light[1]->color[side]>>(16-j*8))&255)/255.f;
    SourceCelPalette colors={0};
#ifndef JGR_CEL_INDEX_REFERENCE
    /* Keep shared vertices indexed if no triangle crosses the light edge.
       Coloring each unique vertex once gives precisely the expanded path's
       colors/UVs/positions, without copying every triangle into GU memory. */
    int split=0;cel_batches++;
    for(unsigned j=0;j+2<b->n_idx;j+=3) {
        int side=cel_values[indices[j]]>0;
        if(side!=(cel_values[indices[j+1]]>0) || side!=(cel_values[indices[j+2]]>0)){split=1;break;}
    }
    if(!split || !material_planes) {
        for(unsigned i=0;i<b->n_vert;i++)v[i].color=source_cel_colour(v[i].color,cel_values[i]>0,rgb,recovery_active ? recovery_offset:NULL,&colors);
        if(material_planes)c->drawn_tris+=draw_selected_material(v,indices,b->n_idx,b->n_vert,material_planes,material_clip_mask);
        else {
            if(split && draw_cel_mixed(c,b,v,indices,rgb,&colors))return;
            DrawVert *resident=v==cached_skin_vertices ? publish_vertices(v,b->n_vert):v;
            unsigned first=0,used=0;DrawVert expanded[192];
            for(unsigned j=0;j<b->n_idx;j+=3) {
                int side=cel_values[indices[j]]>0;
                int cut=side!=(cel_values[indices[j+1]]>0) || side!=(cel_values[indices[j+2]]>0);
                if(!cut) {
                    if(used){ge_submit_draw(GU_TRIANGLES,VFMT&~GU_INDEX_16BIT,used,NULL,publish_vertices(expanded,used));c->drawn_tris+=used/3;used=0;}
                    continue;
                }
                if(j>first){ge_submit_draw(GU_TRIANGLES,VFMT,j-first,indices+first,resident);c->drawn_tris+=(j-first)/3;}
                DrawVert tri[3];float values[3];cel_cut_triangles++;
                for(unsigned k=0;k<3;k++) {
                    unsigned index=indices[j+k];tri[k]=v[index];values[k]=cel_boundary_value(index);
                    const SkinVert *src=(const SkinVert *)(chars_batch_vertices(c,b)+index*c->vert_stride);
                    const PlayerLightVertex *retained=batch_lighting(c,b);
                    unsigned material=retained ? retained[index].material:src->color;
                    /* Retain a material-pass alpha fade, if present. */
                    tri[k].color=(tri[k].color&0xff000000u)|(material&0xffffffu);
                }
                if(used+9>192){ge_submit_draw(GU_TRIANGLES,VFMT&~GU_INDEX_16BIT,used,NULL,publish_vertices(expanded,used));c->drawn_tris+=used/3;used=0;}
                used+=source_cel_triangle_cached(tri,values,expanded+used,rgb,recovery_active ? recovery_offset:NULL,&colors);
                first=j+3;
            }
            if(used){ge_submit_draw(GU_TRIANGLES,VFMT&~GU_INDEX_16BIT,used,NULL,publish_vertices(expanded,used));c->drawn_tris+=used/3;}
            if(b->n_idx>first){ge_submit_draw(GU_TRIANGLES,VFMT,b->n_idx-first,indices+first,resident);c->drawn_tris+=(b->n_idx-first)/3;}
        }
        return;
    }
#endif
    for(unsigned first=0;first<b->n_idx;first+=192) {
        unsigned end=first+192;if(end>b->n_idx)end=b->n_idx;
        /* Most polygons do not cross the light boundary. Reserve only the
           actual clipped output, not nine vertices for every source tri:
           that worst-case reservation overflowed the PSP display list. */
        DrawVert expanded[192*3];unsigned n=0;
        for(unsigned j=first;j+2<end;j+=3) {
            DrawVert tri[3];float values[3];
            for(unsigned k=0;k<3;k++){unsigned index=indices[j+k];tri[k]=v[index];values[k]=cel_values[index];}
            if((values[0]>0)!=(values[1]>0) || (values[1]>0)!=(values[2]>0))
                for(unsigned k=0;k<3;k++)values[k]=cel_boundary_value(indices[j+k]);
            n+=source_cel_triangle_cached(tri,values,expanded+n,rgb,recovery_active ? recovery_offset:NULL,&colors);
        }
        if(n) {
            if(material_planes){c->drawn_tris+=draw_selected_material(expanded,NULL,n,n,material_planes,material_clip_mask);continue;}
            DrawVert *resident=publish_vertices(expanded,n);
            ge_submit_draw(GU_TRIANGLES,VFMT&~GU_INDEX_16BIT,n,NULL,resident);
        }
        c->drawn_tris+=n/3;
    }
}

static unsigned material_applied,material_reused;
void chars_material_profile(unsigned out[2])
{out[0]=material_applied;out[1]=material_reused;material_applied=material_reused=0;}
static unsigned scrolling_wrap(const Chars *c,unsigned tex,float u,float v)
{
    unsigned wrap=char_model_wrap(c,tex);
    if(u)wrap&=~CHAR_CLAMP_U;
    if(v)wrap&=~CHAR_CLAMP_V;
    return wrap;
}
/* Image-only changes share sampler state inside one uninterrupted model
   draw. A full bind always re-establishes it after another renderer ran. */
static unsigned char_bound_layout;
static float model_mip_bias;
void chars_grind_mip_scope(int enabled,const GrindAdMips *ads)
{
    active_ad_mips=enabled ? ads:NULL;
    model_mip_bias=enabled ? GRIND_MIP_BIAS:0.f;
    /* Image-only binds may reuse the same layout across a scope change. */
    char_bound_layout=~0u;
    if(!enabled)sceGuTexLevelMode(GU_TEXTURE_AUTO,0.f);
}
enum { CHAR_AD_RGBA_MIPS=0x100, CHAR_SOURCE_RGBA_MIPS=0x200, CHAR_SOURCE_SHARP=0x400 };
static void char_texture_layout(unsigned layout,int full)
{
    if(!full && char_bound_layout==layout)return;
    if(layout) {
        static const int formats[]={0,GU_PSM_5551,GU_PSM_5650,GU_PSM_4444};
        int rgba_palette=layout&(CHAR_AD_RGBA_MIPS|CHAR_SOURCE_RGBA_MIPS);
        int indexed=rgba_palette || (layout&MODEL_MIP_INDEXED);
        int format=rgba_palette ? GU_PSM_8888:formats[(layout&~MODEL_MIP_INDEXED)>>4];
        float bias=model_mip_bias;
        if(layout&CHAR_SOURCE_RGBA_MIPS)bias=GRIND_MIP_BIAS-(layout&CHAR_SOURCE_SHARP ? 1.f:0.f);
        if(indexed)sceGuClutMode(format,0,0xff,0);
        sceGuTexMode(indexed ? GU_PSM_T8:format,layout&15,0,1);
        sceGuTexLevelMode(GU_TEXTURE_AUTO,bias);
        sceGuTexFilter(GU_LINEAR_MIPMAP_NEAREST,GU_LINEAR);
    }else{
        sceGuClutMode(GU_PSM_8888,0,0xff,0);
        sceGuTexMode(GU_PSM_T8,0,0,1);
        if(char_bound_layout&CHAR_SOURCE_RGBA_MIPS)sceGuTexLevelMode(GU_TEXTURE_AUTO,0.f);
        sceGuTexFilter(GU_LINEAR,GU_LINEAR);
    }
    char_bound_layout=layout;
}
static void char_bind_image(Chars *c,unsigned t,int full)
{
    if(active_ad_mips && active_ad_mips->bank==c && active_ad_mips->pages[t].pixels){
        const GrindAdPage *p=active_ad_mips->pages+t;
        char_texture_layout(CHAR_AD_RGBA_MIPS|p->levels,full);
        grind_ad_bind(c,t,p,0);
    }else if(c->source_mips && c->source_mips[t].pixels){
        const GrindSourcePage *p=c->source_mips+t;
        unsigned levels=p->levels>7 ? 7:p->levels;
        /* With a reduced NPC detail tier already selected, use the original
           128..1 chain. The GE derives LOD from the bound base dimensions. */
        unsigned first=p->levels>7 && lod_level>0;
        char_texture_layout(CHAR_SOURCE_RGBA_MIPS|(p->sharp ? CHAR_SOURCE_SHARP:0)|levels,full);
        grind_ad_bind(c,t,p,first);
    }else{
        char_texture_layout(c->tex[t].mip_layout,full);
        lod_bind_image(c,t);
    }
}
static void bind_tex_image_sampler(Chars *c,int t,unsigned wrap)
{
    char_bind_image(c,(unsigned)t,0);char_set_wrap(wrap);
}
static void bind_tex_image(Chars *c,int t)
{bind_tex_image_sampler(c,t,char_model_wrap(c,(unsigned)t));}
static void bind_tex_sampler(Chars *c,int t,unsigned wrap)
{
    char_bind_image(c,(unsigned)t,1);
    sceGuTexFunc(GU_TFX_MODULATE,GU_TCC_RGBA);char_set_wrap(wrap);
}
static void bind_tex(Chars *c,int t)
{bind_tex_sampler(c,t,char_model_wrap(c,(unsigned)t));}

int getenv_nocull = 0, getenv_nohull = 0, getenv_hullcw = 0;   /* debug toggles (files nocull / nohull / hullcw) */
/* 06dd7c class-3 actors write (fade-depth)/(far-fade) to the material alpha
   and draw additively. Constant GE blend factors leave texture alpha tests,
   bone packets and vertex colours untouched; every state_begin and opaque
   material batch between chars_fade_begin/end applies the same factors. */
static void fade_blend(void)
{
    if(fade_active){sceGuEnable(GU_BLEND);sceGuBlendFunc(GU_ADD,GU_FIX,GU_FIX,fade_colour,0xffffffu-fade_colour);}
    else sceGuDisable(GU_BLEND);
}
void chars_fade_begin(float opacity)
{
    if(!(opacity<1.f)){fade_active=0;return;}
    unsigned alpha=opacity>0.f ? (unsigned)(opacity*255.f+.5f):0u;
    fade_colour=alpha*0x010101u;fade_active=1;
}
void chars_fade_end(void){if(fade_active){fade_active=0;sceGuDisable(GU_BLEND);}}
static void state_begin(int bounded)
{
    shadow_opaque_mode(bounded);
    sceGuEnable(GU_TEXTURE_2D); sceGuEnable(GU_DEPTH_TEST); sceGuDepthMask(GU_FALSE);
    fade_blend(); sceGuEnable(GU_ALPHA_TEST); sceGuAlphaFunc(GU_GREATER, 0x20, 0xff);
    sceGuEnable(GU_CULL_FACE); sceGuFrontFace(GU_CCW);   /* PLAY skaters are wound the other way round from the stage banks; their black outline hulls (no-UV strips, near-black diffuse) must show back faces only */
}
static void state_end(void)
{
    if(shadow_receiver)shadow_receiver(0);
    sceGuDisable(GU_ALPHA_TEST); sceGuEnable(GU_CULL_FACE); sceGuFrontFace(GU_CW); sceGuDisable(GU_TEXTURE_2D);
    sceGumMatrixMode(GU_MODEL); sceGumLoadIdentity();
}
static int cur_tex = -1,cur_tex_lod=-1;
static int player_mesh_skin=-1;
void chars_player_mesh_skin(int slot){player_mesh_skin=slot;}
/* One GU state setup for a run of draws from the same bank (the pedestrian
   loop): state_begin once, the fade blend per actor, state_end when the run
   ends. Any other draw inside the run closes the scope first. */
static int actor_scope_open;static const Chars *actor_scope_bank;
static void actor_scope_break(void){if(actor_scope_open){state_end();actor_scope_open=0;cur_tex=-1;}}
void chars_actor_scope_begin(const Chars *c){actor_scope_break();actor_scope_bank=c;}
void chars_actor_scope_end(void){actor_scope_break();actor_scope_bank=NULL;cur_tex=-1;}
int chars_bind_material_texture(Chars *c,unsigned texture)
{
    if(!c || !c->h || texture>=c->h->n_tex)return 0;
    bind_tex(c,texture);cur_tex=-1;return 1;
}
static int posed_actor_visible(const Chars *c,const JgcChar *ch,float mats[][16],int allow_occlusion)
{
    if(!world_planes || !c->render_radius)return 1;
    float low[3]={INFINITY,INFINITY,INFINITY},high[3]={-INFINITY,-INFINITY,-INFINITY};
    int found=0;
    /* Transform owner-local cubes through the actual animated hierarchy.
       This includes limb extension, nonuniform scale and outline hulls.
       No fixed standing sphere or distance cutoff can eat visible limbs. */
    for(unsigned bi=0;bi<ch->nbones;bi++) {
        float radius=c->render_radius[ch->bone0+bi];if(radius<0)continue;
        found=1;
        for(int axis=0;axis<3;axis++) {
            const float *m=mats[bi]+axis*4;
            float extent=radius*(fabsf(m[0])+fabsf(m[1])+fabsf(m[2]));
            extent+=.01f+(fabsf(m[3])+extent)*1e-5f;
            if(!isfinite(extent) || !isfinite(m[3]))return 1;
            float lo=m[3]-extent,hi=m[3]+extent;
            if(lo<low[axis])low[axis]=lo;
            if(hi>high[axis])high[axis]=hi;
        }
    }
    if(!found)return 1;
    for(int i=0;i<6;i++) {
        const float *p=world_planes[i];float d=p[3];
        for(int axis=0;axis<3;axis++)d+=p[axis]*(p[axis]<0 ? low[axis]:high[axis]);
        if(d<-.01f)return 0;
    }
    if(allow_occlusion && ped_occlusion_query) {
        float center[3],extent[3];
        for(unsigned axis=0;axis<3;axis++) {
            /* A rounded midpoint must never shrink the bound. Include the
               larger endpoint distance plus a scale-aware rounding guard. */
            center[axis]=low[axis]*.5f+high[axis]*.5f;
            float left=center[axis]-low[axis],right=high[axis]-center[axis];
            extent[axis]=left>right ? left:right;
            extent[axis]+=.01f+(fabsf(center[axis])+extent[axis])*1e-5f;
            if(!isfinite(center[axis]) || !isfinite(extent[axis]) || extent[axis]<0)return 1;
        }
        ped_occlusion_tested++;
        if(ped_occlusion_query(ped_occlusion_context,center,extent)){ped_occlusion_hidden++;return 0;}
    }
    if(player_mesh_bounds) {
        memcpy(player_mesh_bounds[0],low,sizeof low);
        memcpy(player_mesh_bounds[1],high,sizeof high);
    }
    return 1;
}
int chars_actor_bounds(const Chars *c,int ci,const float base[16],float center[3],float extent[3])
{
    if(!c || !c->h || (unsigned)ci>=c->h->n_chars || !base || !center || !extent ||
       !c->motion_radius || c->motion_owner || base[12]!=0.f || base[13]!=0.f || base[14]!=0.f || base[15]!=1.f)return 0;
    float radius=c->motion_radius[ci];if(!isfinite(radius) || radius<0.f)return 0;
    for(int axis=0;axis<3;axis++) {
        const float *m=base+axis*4;
        extent[axis]=radius*sqrtf(m[0]*m[0]+m[1]*m[1]+m[2]*m[2])+.05f;
        center[axis]=m[3];
        if(!isfinite(extent[axis]) || !isfinite(center[axis]))return 0;
    }
    return 1;
}
/* A submitted worker packet uses the pose and root from its own completed
   result. Its model's all-motion bounds also cover held visual packets. */
static void shadow_motion_bounds(const Chars *c,int model,const float root[16])
{
    if(!shadow_bounds)return;
    float center[3],extent[3],box[2][3];
    if(!chars_actor_bounds(c,model,root,center,extent)){shadow_bounds(NULL);return;}
    for(unsigned k=0;k<3;k++) {
        box[0][k]=center[k]-extent[k];
        box[1][k]=center[k]+extent[k];
    }
    shadow_bounds(box);
}
static int unposed_actor_visible(const Chars *c,unsigned ci,const float base[16])
{
    float center[3],extent[3];
    if(!world_planes || !chars_actor_bounds(c,(int)ci,base,center,extent))return 1;
    for(int i=0;i<6;i++) {
        const float *p=world_planes[i];float d=p[3];
        for(int axis=0;axis<3;axis++)d+=p[axis]*center[axis]+fabsf(p[axis])*extent[axis];
        if(d<-.05f)return 0;
    }
    return 1;
}
int chars_sphere_visible(const float center[3],float radius)
{
    if(!world_planes || !isfinite(radius) || radius<0)return 1;
    for(int j=0;j<3;j++)if(!isfinite(center[j]))return 1;
    for(int i=0;i<6;i++) {
        const float *p=world_planes[i];float d=p[3];
        for(int j=0;j<3;j++)d+=p[j]*center[j]+fabsf(p[j])*radius;
        if(d<-.05f)return 0;
    }
    return 1;
}
static const float *g_xf;   /* full root matrix override (chars_draw_one_xf) */
static void material_guard_codes(const Chars *,const JgcChar *,float [][16],const float [6][4],unsigned char *,unsigned char *);
static int posed_batch_visible(const Chars *c,const JgcChar *ch,const JgcBatch *batch,const unsigned char *outside)
{
    unsigned any,all;batch_owner_codes(c,ch,batch,NULL,outside,&any,&all);
    return !all;
}
int chars_actor_visible(const Chars *c,int ci,const float root[16])
{return !c || !c->h || (unsigned)ci>=c->h->n_chars ? 1:unposed_actor_visible(c,(unsigned)ci,root);}
#include "char_bind_bound.inc"
static const CharPose *g_pose;
static const Chars *pose_batch_bank;
static int pose_batch_reuse_enabled=1;
typedef struct {int texture_on,cull_on,front_face,texture_setup,identity;} PoseBatchState;
static PoseBatchState pose_batch_state;
/* Owned only by the uninterrupted pickup loop; bank switches reset state. */
static PoseBatchState pickup_state;
static int pickup_scope,pickup_draw_active;
#include "char_traffic_local.inc"
static int pose_span_enabled=1;
void chars_pose_span_mode(int enabled){pose_span_enabled=!!enabled;}
#include "char_ped_shared.inc"
/* The most recent posed hierarchy stays readable until the next posed draw;
   a caller that just drew an actor can reuse its node matrices (rival mist). */
static float posed_mats[CHAR_RENDER_MAX_BONES][16] __attribute__((aligned(16)));
static unsigned posed_serial,posed_serial_bones;
unsigned chars_posed_serial(void){return posed_serial;}
int chars_posed_matrix(unsigned bone,float out[16])
{if(bone>=posed_serial_bones)return 0;memcpy(out,posed_mats[bone],64);return 1;}
static void draw_posed(Chars *c, unsigned ci, float x, float y, float z, float yawrad, int mi, float frame, int mi2, float frame2, float weight, int overlay, float overlay_frame, float overlay_weight)
{
    unsigned posed_started=render_clock();
    const float (*saved_material_planes)[4]=material_planes;
    int floor_clip=final_floor_bank==c && ci<5 && !material_planes && c->vert_stride>=28;
    memset(cel_local_valid,0,sizeof cel_local_valid);
    /* STAGELAST exceeds 64 nodes; DEMO sets reach 381. The 64-bone player
       attachment limit is separate from these full scene hierarchies.
       Scratch is render-thread-only, like the surrounding GU state. */
    float (*mats)[16]=posed_mats;
    GePalette palette={0};
    JgcChar *ch = &c->chars[ci];
    final_indexed_begin(c,ch);
    if (ch->nbones > CHAR_RENDER_MAX_BONES) return;
    {
        unsigned started=render_clock();
        float base[16] __attribute__((aligned(16))), yawm[16];
        if (g_xf) memcpy(base, g_xf, 64);
        else { m_ident(base); base[3] = x; base[7] = y; base[11] = z;
        float cy = cosf(yawrad), sy = sinf(yawrad);
        m_ident(yawm); yawm[0] = cy; yawm[2] = sy; yawm[8] = -sy; yawm[10] = cy; chars_affine_multiply(base, base, yawm); }
        if(!g_pose && overlay<0 && (mi2<0 || (weight>=0.f && weight<=1.f)) && !unposed_actor_visible(c,ci,base)) {
            bounds_us+=render_clock()-started;actors_culled++;return;
        }
        /* Original dense pedestrian walk (0ba8d8) consumes each node's pose
           directly. ME already built these locals: acquire the whole span
           once, without copying unused channels or looking up every bone.
           Blended/custom poses retain their channel-based path. */
        RenderMathScope math;render_math_scope_begin(&math);
        const float *locals=pickup_draw_active && !g_pose && mi2<0 && overlay<0 ?
            pickup_local_matrix(c,ci,mi,frame):NULL;
        if(!locals && pose_span_enabled && !g_pose && mi2<0 && overlay<0)
            locals=chars_pose_locals(c,ch,mi,frame);
        CharSampleSpan primary,secondary,over;
        if(!locals) {
            if(!g_pose)chars_sample_span_begin(c,ch,mi,frame,&primary);
            if(mi2>=0)chars_sample_span_begin(c,ch,mi2,frame2,&secondary);
            if(overlay>=0)chars_sample_span_begin(c,ch,overlay,overlay_frame,&over);
        }
        if(locals)for(unsigned bi=0;bi<ch->nbones;bi++) {
            const JgcBone *b=c->bones+ch->bone0+bi;
            m_mul(mats[bi],b->parent>=0 ? mats[b->parent-(int)ch->bone0]:base,locals+bi*16);
        }
        else for (unsigned bi = 0; bi < ch->nbones; bi++) {
            JgcBone *b = &c->bones[ch->bone0 + bi]; CharPose pose;
            if (g_pose) pose=g_pose[bi];else chars_sample_span(&primary,bi,&pose);
            if (mi2>=0) { CharPose other; chars_sample_span(&secondary,bi,&other); chars_blend_pose(&pose,&other,weight); }
            if (overlay>=0) chars_overlay_span(&over,bi,overlay_weight,&pose);
            float local[16] __attribute__((aligned(16)));
            /* Keep the old path selectable for a frozen hardware A/B.
               A failed span lookup already proves no local is ready. */
            const float *prepared=!pose_span_enabled && !g_pose && mi2<0 && overlay<0 ?
                chars_pose_local(c,ch,mi,frame,bi):NULL;
            if(!prepared && g_pose && pose_batch_bank==c && mi2<0 && overlay<0)
                prepared=traffic_local_matrix(c,&pose);
            if(!prepared){node_matrix(local,pose.ev,pose.pos,pose.ang,pose.scl);prepared=local;}
            m_mul(mats[bi], b->parent >= 0 ? mats[b->parent - (int)ch->bone0] : base, prepared);
        }
        /* Ordinary native pedestrians own these registers until their point
           transform finishes. All other renderers retain the original scope. */
        int shared_math=ped_math_enabled && ped_packet_scope && ped_shared_enabled &&
            !ped_transform_mode && c==ped_native_bank && ped_native_eligible(c) &&
            !g_pose && mi2<0 && overlay<0;
        if(!shared_math)render_math_scope_end(&math);
        pose_us+=render_clock()-started;posed_bones+=ch->nbones;posed_serial++;posed_serial_bones=ch->nbones;
        float receiver_box[2][3];
        int capture_receiver=shadow_bounds && !player_mesh_bounds;
        if(capture_receiver)chars_player_mesh_capture_bounds(receiver_box);
        started=render_clock();int visible=posed_actor_visible(c,ch,mats,
            ped_packet_scope && !g_pose && !g_xf && mi2<0 && overlay<0);
        bounds_us+=render_clock()-started;
        if(capture_receiver) {
            chars_player_mesh_capture_bounds(NULL);
            if(visible)shadow_bounds(receiver_box);
        }
        if(!visible){render_math_scope_end(&math);actors_culled++;return;}
        unsigned char cross[CHAR_RENDER_MAX_BONES],outside[CHAR_RENDER_MAX_BONES];
        if(batch_planes)material_guard_codes(c,ch,mats,batch_planes,cross,outside);
        unsigned char floor_cross[CHAR_RENDER_MAX_BONES],floor_outside[CHAR_RENDER_MAX_BONES];
        if(floor_clip)material_guard_codes(c,ch,mats,final_floor_guard,floor_cross,floor_outside);
        if(lod_level){lod_profile.texture_actors++;if(lod_level==2)lod_profile.hull_actors++;}
        lod_profile.actors++;
        int native_drawn=draw_ped_shared(c,ci,mats,&math);
        render_math_scope_end(&math);
        if(native_drawn) {
            posed_total_us+=render_clock()-posed_started;return;
        }
        ped_transform_begin(c,ch);
        /* The PLAY banks contain enlarged, near-black no-UV shells for the
           cel outline.  Draw every bone's shell before any body surface.
           Per-bone body-then-shell ordering let a later arm/shoulder shell
           overwrite the torso and produced large black wedges. */
        int actor_layers=event_actor_material || movie_cel_guard || actor_glow_geometry(ch);
        unsigned plan_kind=actor_layers ? 1:0;
        DrawPlan *plan=draw_plan_get(c,ci,plan_kind);
        unsigned group_limit=plan ? plan->group_limit:ge_group_limit(c,ch);
        int texture_on=-1,cull_on=-1,front_face=-1,event_flags=-1,texture_setup=0;
        /* Traffic and pickup scopes own uninterrupted ordinary draws. No
           external draw changes GU state inside a bank run. Geometry,
           pass order and each actor's bone palette remain independent. */
        PoseBatchState *reuse=NULL;
        if(!actor_layers && !floor_clip && c->vert_stride>=28) {
            if(pose_batch_reuse_enabled && pose_batch_bank==c && g_pose) {
                reuse=&pose_batch_state;traffic_reuse_profile.state_draws++;
            } else if(pickup_draw_active)reuse=&pickup_state;
        }
        if(reuse){texture_on=reuse->texture_on;cull_on=reuse->cull_on;
            front_face=reuse->front_face;texture_setup=reuse->texture_setup;}
        for (int pass = 0; pass < (actor_layers ? 3:2); pass++) {
            int want_hull = pass == 0;
            unsigned skip=0;
            if (want_hull && getenv_nohull) continue;
            if(want_hull && lod_level==2) {
                DrawPlanCursor hulls=draw_plan_begin(plan,plan_kind,pass);
                unsigned bi,bt;DrawPlanEntry *entry;
                while(draw_plan_next(&hulls,c,ch,&bi,&bt,&entry))lod_profile.hull_triangles+=c->batch[bt].n_idx/3;
                continue;
            }
            float ident[16]; if (c->vert_stride >= 28 && (!reuse || !reuse->identity)) {
                m_ident(ident);gu_model(ident);if(reuse)reuse->identity=1;
            }
            DrawPlanCursor it=draw_plan_begin(plan,plan_kind,pass);
            unsigned bi,bt,last_bone=~0u;DrawPlanEntry *entry;
            while(draw_plan_next(&it,c,ch,&bi,&bt,&entry)) {
                    skin_batch_bone=bi;
                    if(c->vert_stride==24 && bi!=last_bone){gu_model(mats[bi]);last_bone=bi;}
                    JgcBatch *B = &c->batch[bt];
                    if(bt<skip)continue;
                    if(batch_planes && !posed_batch_visible(c,ch,B,outside))continue;
                    if(floor_clip) {
                        unsigned any,all;batch_owner_codes(c,ch,B,floor_cross,floor_outside,&any,&all);
                        final_floor_batch_codes(c,ch,B,mats,&any,&all);
                        final_clip_profile.batches++;
                        if(all){final_clip_profile.outside_batches++;continue;}
                        material_planes=any ? final_floor_view:NULL;material_clip_mask=63;
                        if(any)final_clip_profile.clipped_batches++;else final_clip_profile.safe_batches++;
                    }
                    /* Typed EVENT bodies use Ninja mode 0, just like PLAY.
                       Their strip alpha bit must not turn the entire officer
                       into a depthless translucent object. Retain explicit
                       additive siren materials after the solid body. */
                    int additive=actor_layers && (B->flags&17)==17 && ((B->flags>>8)&7)==1;
                    if(movie_cel_guard && additive) {
                        /* The police beacon sweeps its light card across the
                           camera. Clip before the GE range check. Additive
                           strips are the final pass for this model. */
                        material_planes=movie_cel_guard;
                        material_clip_mask=63;
                    }
                    garage_list_batch(B->n_vert,B->n_idx,material_planes!=NULL);
                    int ef=additive ? (int)(B->flags&0x1f1):0;
                    if(actor_layers && event_flags!=ef) {
                        event_flags=ef;
                        if(additive){if(shadow_receiver)shadow_receiver(0);}else shadow_opaque_mode(1);
                        if(additive) {
                            static const int factors[8]={GU_FIX,GU_FIX,GU_OTHER_COLOR,GU_ONE_MINUS_OTHER_COLOR,
                                GU_SRC_ALPHA,GU_ONE_MINUS_SRC_ALPHA,GU_DST_ALPHA,GU_ONE_MINUS_DST_ALPHA};
                            unsigned src=(B->flags>>5)&7;
                            sceGuEnable(GU_BLEND);sceGuBlendFunc(GU_ADD,factors[src],GU_FIX,src==1 ? 0xffffff:0,0xffffff);
                            sceGuDisable(GU_ALPHA_TEST);sceGuDepthMask(GU_TRUE);
                        } else {
                            fade_blend();sceGuEnable(GU_ALPHA_TEST);sceGuDepthMask(GU_FALSE);
                        }
                    }
                    int textured=!(B->flags&4),culled=!(B->flags&2) && !getenv_nocull;
                    if(textured!=texture_on) {
                        if(textured)sceGuEnable(GU_TEXTURE_2D);else sceGuDisable(GU_TEXTURE_2D);
                        texture_on=textured;material_applied++;
                    } else material_reused++;
                    int texture=player_mesh_skin>=0 && B->tex==0 ? player_mesh_skin:B->tex;
                    if(textured && (texture!=cur_tex || cur_tex_lod!=lod_level)) {
                        if(!texture_setup){bind_tex(c,texture);texture_setup=1;}
                        else bind_tex_image(c,texture);
                        cur_tex=texture;cur_tex_lod=lod_level;
                    }
                    if(culled!=cull_on) {
                        if(culled)sceGuEnable(GU_CULL_FACE);else sceGuDisable(GU_CULL_FACE);
                        cull_on=culled;material_applied++;
                    } else material_reused++;
                    int face=(B->flags&8) && getenv_hullcw ? GU_CW:GU_CCW;
                    if(culled && face!=front_face){sceGuFrontFace(face);front_face=face;material_applied++;}
                    else if(culled)material_reused++;
                    unsigned limit=entry && entry->group_end ? entry->group_end:group_limit;
                    if(entry && entry->group_end==bt+1)plan_profile.group_skipped++;
                    {unsigned ge_started=render_clock();
                     int ge_handled=(!batch_planes && !floor_clip && limit>bt+1 && draw_ge_skin_range(c,ch,B,mats,&palette,limit,&skip,entry ? &entry->group_end:NULL,NULL)) ||
                        draw_ge_skin(c,ch,B,mats,&palette);
                     ge_skin_us+=render_clock()-ge_started;
                     if(ge_handled)continue;}
                    void *v = c->vert_stride >= 28 ? (void *)skin_batch(c, ch, B, mats) : chars_batch_vertices(c,B);
                    if(c->vert_stride>=28){unsigned skin_started=render_clock();draw_skin(c,B,v,chars_batch_indices(c,B));draw_skin_us+=render_clock()-skin_started;}
                    else {ge_submit_draw(GU_TRIANGLES,VFMT,B->n_idx,chars_batch_indices(c,B),v);c->drawn_tris+=B->n_idx/3;}
            }
        }
        if(!event_actor_material && actor_layers && event_flags>0) {
            fade_blend();sceGuEnable(GU_ALPHA_TEST);sceGuDepthMask(GU_FALSE);
            shadow_opaque_mode(1);
        }
        if(reuse){reuse->texture_on=texture_on;reuse->cull_on=cull_on;
            reuse->front_face=front_face;reuse->texture_setup=texture_setup;}
    }
    material_planes=saved_material_planes;
    ped_transform_active=0;
    posed_total_us+=render_clock()-posed_started;
}

#include "char_title_logo.inc"
#include "char_actor_me.inc"
void chars_draw_range(Chars *c, const float planes[6][4], int first, int last)
{
    state_begin(1); cur_tex = -1;
    for (int ci = first; ci <= last && ci < (int)c->h->n_chars; ci++) {
        JgcChar *ch = &c->chars[ci]; int vis = 1;
        for (int i = 0; i < 6 && vis; i++) if (planes[i][0]*ch->x + planes[i][1]*(ch->y + 10) + planes[i][2]*ch->z + planes[i][3] < -25.f) vis = 0;
        if (!vis) continue;
        int mi = ch->motion0 + ((c->motion_sel % (int)ch->nmotions) + (int)ch->nmotions) % (int)ch->nmotions;
        draw_posed(c, ci, ch->x, ch->y, ch->z, ch->yaw * 3.14159265f / 180.f, mi, c->frame, -1, 0.f, 0.f, -1, 0.f, 0.f);
    }
    state_end();
}
void chars_draw(Chars *c, const float planes[6][4]) { c->drawn_tris = 0; chars_draw_range(c, planes, 0, (int)c->h->n_chars - 1); }
/* Original effect meshes are not cel-outline characters. The effect export
   records draw-path-specific culling (spark mode 1 has no face culling),
   blend factors and vertex alpha. Do not apply the character hull pass or
   the 0x20 alpha cutoff to their fading vertex colours. */
static float material_matrices[CHAR_RENDER_MAX_BONES][16] __attribute__((aligned(16)));
unsigned chars_prepare_material_light(Chars *c,unsigned ci,const float root[16],const CharPose *poses,const unsigned char *stable,const CharLight *light)
{
    if(c->vert_stride!=40 || ci>=c->h->n_chars || !light)return 0;
    final_indexed_forget(c);
    const JgcChar *ch=c->chars+ci;
    if(ch->nbones>CHAR_RENDER_MAX_BONES)return 0;
    RenderMathState math;render_math_begin(&math);
    for(unsigned i=0;i<ch->nbones;i++) {
        float local[16] __attribute__((aligned(16)));node_matrix(local,poses[i].ev,poses[i].pos,poses[i].ang,poses[i].scl);
        int parent=c->bones[ch->bone0+i].parent-(int)ch->bone0;
        m_mul(material_matrices[i],parent>=0 ? material_matrices[parent]:root,local);
    }
    render_math_end(&math);
    float direction[3],rgb[3];memcpy(direction,light->direction,12);
    if(!light->raw_direction){float n=sqrtf(direction[0]*direction[0]+direction[1]*direction[1]+direction[2]*direction[2]);if(n>0)for(int j=0;j<3;j++)direction[j]/=n;}
    for(int j=0;j<3;j++)rgb[j]=((light->color[0]>>(16-j*8))&255)/255.f;
    unsigned prepared=0;
    for(unsigned bi=0;bi<ch->nbones;bi++) {
        const JgcBone *bone=c->bones+ch->bone0+bi;
        for(unsigned j=0;j<bone->nbatch;j++) {
            JgcBatch *b=c->batch+bone->batch0+j;
            if(((b->flags>>12)&3)!=1 || (b->flags&(8|2048)))continue;
            SkinVert *v=(SkinVert *)chars_batch_vertices(c,b);int safe=1;
            for(unsigned k=0;k<b->n_vert;k++) {
                const SkinVert *p=(const void*)((const unsigned char*)v+k*40);
                unsigned owner=p->bone<ch->nbones ? p->bone:0;
                if(!stable[owner]){safe=0;break;}
            }
            if(!safe)continue;
            unsigned owner=~0u;float local[3]={0};
            for(unsigned k=0;k<b->n_vert;k++) {
                SkinVert *p=(void*)((unsigned char*)v+k*40);
                if(!(p->pad&1))continue;
                unsigned o=p->bone<ch->nbones ? p->bone:0;
                if(owner!=o){owner=o;const float *m=material_matrices[o];
                    for(int r=0;r<3;r++){double d=(double)m[r]*direction[0];d+=(double)m[4+r]*direction[1];d+=(double)m[8+r]*direction[2];local[r]=(float)d;}}
                p->color=source_light_normal_colour(p->color,rgb,local,(const float*)((unsigned char*)p+28),light->diffuse,light->ambient);
            }
            b->flags&=~0x3000u;prepared+=b->n_vert;
        }
    }
    return prepared;
}
unsigned chars_prepare_movie_light(Chars *c,unsigned ci,const CharPose *poses,const unsigned char *stable,const CharLight *light)
{float root[16];m_ident(root);return chars_prepare_material_light(c,ci,root,poses,stable,light);}
void chars_prepare_movie_materials(Chars *c)
{
    if(c->vert_stride!=40)return;
    /* DEMO's textured intensity polygons use the scene light RGB. The
       Love Shockers mural carries the unlit strip bit, yet its original
       PVR vertices still receive the stage intensity (0.47 in that shot).
       Apply this rule only to movie vertices with source normals. */
    for(unsigned i=0;i<c->h->n_batches;i++) {
        JgcBatch *b=c->batch+i;
        /* The PVR skyline overlays blend against the opaque scene's
           destination alpha (one). On PSP framebuffer alpha is stencil,
           so GU_DST_ALPHA would replace the background with black. */
        if((b->flags&(17u|(7u<<5)|(7u<<8)))==(17u|(4u<<5)|(6u<<8)))
            b->flags=(b->flags&~(7u<<8))|(1u<<8);
        if(((b->flags>>12)&3)!=1 || (b->flags&4))continue;
        unsigned char *verts=chars_batch_vertices(c,b);
        for(unsigned k=0;k<b->n_vert;k++) {
            SkinVert *v=(void *)(verts+k*40);
            if(v->pad&1) {
                b->flags&=~8u;
                v->color|=0x00ffffffu;
            }
        }
    }
}
/* Reuse the bank's conservative owner-local cubes: only batches crossing
   the guard band need CPU skinning/clipping. A shared outside-plane bit
   rejects the entire convex batch; otherwise preserve every triangle. */
#include "char_material_bounds.h"
#include "char_material_bounds.inc"
#include "char_material_codes.h"
static void material_guard_codes(const Chars *c,const JgcChar *ch,float mats[][16],const float planes[6][4],unsigned char *cross,unsigned char *outside)
{
    for(unsigned i=0;i<ch->nbones;i++) {
#ifdef JGR_MATERIAL_CLIP_REFERENCE
        if(planes==material_planes){cross[i]=63;outside[i]=0;continue;}
#endif
        unsigned owner=ch->bone0+i;
        const CharMaterialBounds *box=material_bounds_bank==c && material_bounds ? material_bounds+owner:NULL;
        material_owner_guard_codes(mats[i],c->render_radius ? c->render_radius[owner]:-1.f,box,planes,cross+i,outside+i);
    }
}
#include "char_material_instance.inc"
#include "char_bind_geometry.inc"
static int material_bind_pose;
static int material_plan_has_pass(const Chars *c,unsigned ci,unsigned kind,unsigned pass,const DrawPlan *plan)
{
    if(plan)return plan->pass[pass]!=plan->pass[pass+1];
    /* Disabled/full plan caches retain the same hierarchy-order predicate.
       Keep zero-index batches: their material state is still meaningful. */
    DrawPlanCursor it=draw_plan_begin(NULL,kind,pass);
    unsigned bone,batch;DrawPlanEntry *entry;
    return draw_plan_next(&it,c,c->chars+ci,&bone,&batch,&entry);
}
int chars_material_pass_present(Chars *c,int ci,int pass)
{
    if(!c || !c->h || (unsigned)ci>=c->h->n_chars || (unsigned)pass>1)return 0;
    return material_plan_has_pass(c,(unsigned)ci,2,(unsigned)pass,draw_plan_get(c,(unsigned)ci,2));
}
/* JGC supplies bits 0..13. Load-time decal classes use the upper two. */
enum { MATERIAL_DECAL=1u<<14, MATERIAL_CLOSE_DECAL=2u<<14 };
static void material_decal_depth(unsigned flags,unsigned *current)
{
    unsigned priority=flags&(MATERIAL_DECAL|MATERIAL_CLOSE_DECAL);
    if(priority!=*current){
        unsigned offset=priority==MATERIAL_CLOSE_DECAL ? 8:GE_DECAL_DEPTH_BIAS;
        sceGuDepthOffset(priority ? offset:0);
        *current=priority;
    }
}
/* The ordinary renderer and the ME packet consumer use exactly the same
   texture, blend, depth receiver and draw-order state. The ME produces data;
   this thread owns the live GU context. */
typedef struct {
    int blend,depth,texture,cull,front_set,external_bound,source_tex;
    unsigned decal_priority;
} MaterialPassState;
static void material_pass_begin(MaterialPassState *state,const float *model)
{
    static const float identity[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    *state=(MaterialPassState){.blend=-2,.depth=-1,.texture=-1,.cull=-1,.source_tex=-1};
    gu_model(model ? model:identity);cur_tex=-1;
    if(background_planes && !citysky_depth_masked())sceGuDisable(GU_DEPTH_TEST);else sceGuEnable(GU_DEPTH_TEST);
    sceGuDisable(GU_ALPHA_TEST);
}
static int material_batch_state(MaterialPassState *state,Chars *c,const JgcBatch *b,
                                const unsigned short *texture_map,int transparent,int clipped)
{
    garage_list_batch(b->n_vert,b->n_idx,clipped);
    if (transparent) {
        material_decal_depth(b->flags,&state->decal_priority);
        static const int factors[8]={GU_FIX,GU_FIX,GU_OTHER_COLOR,GU_ONE_MINUS_OTHER_COLOR,
            GU_SRC_ALPHA,GU_ONE_MINUS_SRC_ALPHA,GU_DST_ALPHA,GU_ONE_MINUS_DST_ALPHA};
        unsigned src=(b->flags&16) ? (b->flags>>5)&7 : 4;
        unsigned dst=(b->flags&16) ? (b->flags>>8)&7 : 5;
        int key=(int)((src<<3)|dst);
        if(state->blend!=key) {
            sceGuEnable(GU_BLEND);sceGuBlendFunc(GU_ADD,factors[src],factors[dst],src==1 ? 0xffffff : 0,dst==1 ? 0xffffff : 0);
            state->blend=key;
        }
    }
    else if(state->blend!=-1){fade_blend();state->blend=-1;}
    int depth=background_planes || (transparent && c->blend_depth_texture!=b->tex+1u) ? GU_TRUE:GU_FALSE;
    if(state->depth!=depth){sceGuDepthMask(depth);state->depth=depth;if(shadow_receiver)shadow_receiver(!depth);}
    if (b->flags&4) {
        if(state->texture!=0){sceGuDisable(GU_TEXTURE_2D);state->texture=0;}
        cur_tex=-1;
    }
    else if(external_pixels) {
        if(state->texture!=1){sceGuEnable(GU_TEXTURE_2D);state->texture=1;}
        if(!state->external_bound) {
            sceGuTexMode(GU_PSM_4444,0,0,0);
            sceGuTexImage(0,external_width,external_height,external_width,external_pixels);
            sceGuTexFunc(GU_TFX_MODULATE,GU_TCC_RGBA);sceGuTexFilter(GU_LINEAR,GU_LINEAR);
            sceGuTexWrap(GU_CLAMP,GU_CLAMP);state->external_bound=1;
        }
        cur_tex=-1;
    } else {
        unsigned t=texture_map ? texture_map[b->tex]:b->tex;
        if(t>=c->h->n_tex)return 0;
        if(state->texture!=1){sceGuEnable(GU_TEXTURE_2D);state->texture=1;}
        if(cur_tex!=(int)t || (texture_map && state->source_tex!=(int)b->tex)){
            unsigned wrap=(int)t==material_uv_texture ? scrolling_wrap(c,b->tex,material_uv_u,material_uv_v):char_model_wrap(c,b->tex);
            if(cur_tex!=(int)t){
                bind_tex_sampler(c,t,wrap);cur_tex=t;
                if(material_uv_texture>=0)sceGuTexOffset((int)t==material_uv_texture?material_uv_u:0.f,(int)t==material_uv_texture?material_uv_v:0.f);
            }else char_set_wrap(wrap);
            state->source_tex=b->tex;
        }
    }
    int cull=!(b->flags&2);
    if(state->cull!=cull) {
        if(cull)sceGuEnable(GU_CULL_FACE);else sceGuDisable(GU_CULL_FACE);
        state->cull=cull;
    }
    if(cull && !state->front_set) {
        sceGuFrontFace(GU_CCW);state->front_set=1;
        /* JGC flag 8 comes from Ninja strip bit 0 (ignore light),
           not an instruction to reverse the face. Original mode-2
           dispatch tables 2ab3f0/2ac3f0 use the same triangle
           emitter with bit 0 set or clear. Only strip bit 0x10
           selects their two-sided emitters. The generic material
           pass must not apply the character hull debug heuristic. */
    }
    return 1;
}
static void material_pass_end(const MaterialPassState *state)
{
    if(material_uv_texture>=0)sceGuTexOffset(0.f,0.f);
    if(state->decal_priority)sceGuDepthOffset(0);
    sceGuDepthMask(GU_FALSE);sceGuDisable(GU_BLEND);state_end();
}
#include "char_grind_me.inc"
void chars_draw_material_pass(Chars *c,int ci,const float *xf,const CharPose *poses,int motion,float frame,float alpha,const unsigned short *texture_map,int only_pass)
{
    if ((unsigned)ci>=c->h->n_chars || alpha<=0.f || only_pass < -1 || only_pass > 1) return;
    unsigned plan_kind=alpha<1.f ? 3:2;DrawPlan *plan=NULL;
    if(only_pass>=0) {
        plan=draw_plan_get(c,(unsigned)ci,plan_kind);
        if(!material_plan_has_pass(c,(unsigned)ci,plan_kind,(unsigned)only_pass,plan))return;
    }
    memset(cel_local_valid,0,sizeof cel_local_valid);
    GePalette palette={0};
    const JgcChar *ch=&c->chars[ci];float (*mats)[16]=material_matrices;
    final_indexed_begin(c,ch);
    if (ch->nbones>CHAR_RENDER_MAX_BONES || c->vert_stride<28) return;
    const CharBindGeometry *fixed=material_bind_pose && material_cache_enabled ? bind_geometry:NULL;
    if(fixed && (fixed->bank!=c || fixed->model!=(unsigned)ci || memcmp(fixed->root,xf,64) ||
       !chars_bind_geometry_matches(fixed,scene_light[0])))fixed=NULL;
    int cached;CharMaterialInstance *instance=NULL;
    {FPS_RENDER_DETAIL(cache_detail,FPS_RENDER_HOUSE_CACHE);
    cached=material_fast_enabled && material_fast_active && material_resident_enabled && ge_packets_active && only_pass>=0 && alpha==1.f &&
        !poses && !batch_planes && !background_planes && !final_floor_bank &&
        (!world_planes || world_planes==material_planes) && (fixed || material_cached_pass(c,ch,plan,(unsigned)only_pass));
    }
    if(cached){material_fast_work[0]++;material_fast_work[1]+=ch->nbones;}
    else {
    unsigned started=render_clock();
    {FPS_RENDER_DETAIL(bounds_detail,FPS_RENDER_HOUSE_BOUNDS);
     if(!poses && !unposed_actor_visible(c,(unsigned)ci,xf)){bounds_us+=render_clock()-started;actors_culled++;return;}}
    int mi=!material_bind_pose && ch->nmotions ? (int)ch->motion0+((motion%(int)ch->nmotions)+(int)ch->nmotions)%(int)ch->nmotions : -1;
    unsigned prop_pose_started=prop_work_clock();
    {FPS_RENDER_DETAIL(pose_detail,FPS_RENDER_HOUSE_POSE);
     if(only_pass>=0 && alpha==1.f && !batch_planes && !background_planes && !final_floor_bank)
         instance=material_instance_prepare(c,(unsigned)ci,xf,poses,mi,frame);
     mats=instance ? instance->matrices:prepare_hierarchy(c,(unsigned)ci,xf,poses,mi,frame,-1,0,0,-1,0,0,material_matrices,only_pass>=0);}
    prop_work_pose_end(prop_pose_started);
    pose_us+=render_clock()-started;
    started=render_clock();int visible;
    {FPS_RENDER_DETAIL(bounds_detail,FPS_RENDER_HOUSE_BOUNDS);visible=material_instance_visible(instance,c,ch,mats);}
    bounds_us+=render_clock()-started;
    if(!visible){actors_culled++;return;}
    }
    const float (*saved_clip_planes)[4]=material_planes;
    int saved_readonly=material_cache_readonly;material_cache_readonly=alpha==1.f;
    int floor_clip=final_floor_bank==c && ci<5 && !material_planes;
    const float (*clip_planes)[4]=floor_clip ? final_floor_view:material_planes;
    unsigned char cross[CHAR_RENDER_MAX_BONES],outside[CHAR_RENDER_MAX_BONES];
    unsigned char visible_cross[CHAR_RENDER_MAX_BONES],visible_outside[CHAR_RENDER_MAX_BONES];
    {FPS_RENDER_DETAIL(bounds_detail,FPS_RENDER_HOUSE_BOUNDS);
    if(!cached && clip_planes && (material_selective || floor_clip))material_instance_codes(instance,c,ch,mats,floor_clip ? final_floor_guard:clip_planes,cross,outside);
    if(batch_planes)material_guard_codes(c,ch,mats,batch_planes,visible_cross,visible_outside);
    }
    MaterialPassState state;material_pass_begin(&state,NULL);
    /* PVR submits opaque geometry before its translucent list, regardless
       of hierarchy order. This applies to rooms as well as HUD masks:
       garage walls must not overwrite the already-drawn chain-link alpha. */
    if(!plan)plan=draw_plan_get(c,ci,plan_kind);
    for(int pass=0;pass<2;pass++) {
        if(only_pass>=0 && pass!=only_pass)continue;
        DrawPlanCursor it=draw_plan_begin(plan,plan_kind,pass);
        unsigned i,j;DrawPlanEntry *entry;
        while(draw_plan_next(&it,c,ch,&i,&j,&entry)) {
            if(material_hidden_meshes && i<16 && (material_hidden_meshes&(1u<<i)))continue;
            const JgcBatch *b=&c->batch[j];skin_batch_bone=i;
            const BindGeometryBatch *bound=cached && fixed ? fixed->batch+(j-fixed->first):NULL;
            MaterialCacheEntry *resident=cached && !bound ? material_cache_peek(c,b):NULL;
            int transparent=pass;
            {FPS_RENDER_DETAIL(bounds_detail,FPS_RENDER_HOUSE_BOUNDS);
            if(batch_planes && !posed_batch_visible(c,ch,b,visible_outside))continue;
            material_planes=clip_planes;
            material_clip_mask=63;
            if(floor_clip)final_clip_profile.batches++;
            if(clip_planes && (material_selective || floor_clip)){
                unsigned any,all;
                if(bound)material_bound_codes(bound->low,bound->high,clip_planes,&any,&all);
                else if(cached)material_cached_codes(resident,clip_planes,&any,&all);
                else batch_owner_codes(c,ch,b,cross,outside,&any,&all);
                if(floor_clip)final_floor_batch_codes(c,ch,b,mats,&any,&all);
                if(all){if(cached)material_fast_work[3]++;if(floor_clip)final_clip_profile.outside_batches++;continue;}
                if(!any)material_planes=NULL;
                else material_clip_mask=floor_clip ? 63:any;
                if(floor_clip){if(any)final_clip_profile.clipped_batches++;else final_clip_profile.safe_batches++;}
            }
            }
            {FPS_RENDER_DETAIL(material_detail,FPS_RENDER_HOUSE_MATERIAL);
            if(!material_batch_state(&state,c,b,texture_map,transparent,material_planes!=NULL))continue;
            }
            int sorted=transparent && material_sort_forward;
#if JGR_ACTOR_TIMING_FORCE
            unsigned ge_started=render_clock();
            int ge_handled=!cached && !sorted && alpha==1.f && draw_ge_skin(c,ch,b,mats,&palette);
            ge_skin_us+=render_clock()-ge_started;
            if(ge_handled)continue;
#else
            if(!cached && !sorted && alpha==1.f && draw_ge_skin(c,ch,b,mats,&palette))continue;
#endif
            if(!cached && final_cel_packet_draw(c,ch,b,mats,alpha,sorted))continue;
            DrawVert *v;
            {FPS_RENDER_DETAIL(skin_detail,FPS_RENDER_HOUSE_SKIN);
            if(cached) {
                material_fast_work[2]++;material_cache_profile.hits++;material_cache_profile.vertices+=b->n_vert;
                cel_values=NULL;v=bound ? fixed->vertices+bound->start:material_cache_resident(resident,1);
            } else v=skin_batch(c,ch,b,mats);
            }
            if (alpha<1.f) for (unsigned k=0;k<b->n_vert;k++)
                v[k].color=(v[k].color&0xffffffu)|((unsigned)((v[k].color>>24)*alpha)<<24);
            const unsigned short *indices=chars_batch_indices(c,b);
            if(sorted){FPS_RENDER_DETAIL(sort_detail,FPS_RENDER_HOUSE_SORT);indices=material_depth_indices(v,indices,b->n_idx);}
#if JGR_ACTOR_TIMING_FORCE
            unsigned skin_started=render_clock();
#endif
            {FPS_RENDER_DETAIL(clip_detail,FPS_RENDER_HOUSE_CLIP);draw_skin(c,b,v,indices);}
            final_cel_packet_end();
#if JGR_ACTOR_TIMING_FORCE
            draw_skin_us+=render_clock()-skin_started;
#endif
        }
    }
    material_planes=saved_clip_planes;
    material_cache_readonly=saved_readonly;
    material_clip_mask=63;
    material_pass_end(&state);
}
void chars_draw_material(Chars *c,int ci,const float *xf,const CharPose *poses,int motion,float frame,float alpha,const unsigned short *texture_map)
{ chars_draw_material_pass(c,ci,xf,poses,motion,frame,alpha,texture_map,-1); }
void chars_draw_material_alpha_clipped(Chars *c,int ci,const float *xf,float alpha,const unsigned short *texture_map,const float planes[6][4])
{
    material_planes=planes;material_selective=1;
    chars_draw_material_pass(c,ci,xf,NULL,-1,0,alpha,texture_map,-1);
    material_planes=NULL;material_selective=0;
}
void chars_draw_material_motion_clipped(Chars *c,int ci,const float *xf,int motion,float frame,float alpha,const float planes[6][4])
{
    material_planes=planes;material_selective=1;
    chars_draw_material_pass(c,ci,xf,NULL,motion,frame,alpha,NULL,-1);
    material_planes=NULL;material_selective=0;
}
void chars_draw_material_pass_clipped(Chars *c,int ci,const float *xf,int motion,float frame,int pass,const float planes[6][4])
{
    material_planes=planes;material_selective=1;
    chars_draw_material_pass(c,ci,xf,NULL,motion,frame,1.f,NULL,pass);
    material_planes=NULL;material_selective=0;
}
void chars_draw_material_pose_clipped(Chars *c,int ci,const float *xf,const CharPose *poses,int pass,const float planes[6][4])
{
    material_planes=planes;material_selective=1;
    chars_draw_material_pass(c,ci,xf,poses,0,0,1.f,NULL,pass);
    material_planes=NULL;material_selective=0;
}
void chars_draw_material_bind_clipped(Chars *c,int ci,const float *xf,int pass,const float planes[6][4])
{
    /* Bind geometry can use the load-time conservative motion bound before
       sampling a single bone. No intermediate caller-owned pose array. */
    material_bind_pose=1;
    chars_draw_material_pass_clipped(c,ci,xf,0,0,pass,planes);
    material_bind_pose=0;
}
void chars_draw_material_bind_meshes_clipped(Chars *c,int ci,const float *xf,int pass,const float planes[6][4],unsigned hidden_meshes)
{
    material_hidden_meshes=hidden_meshes;
    chars_draw_material_bind_clipped(c,ci,xf,pass,planes);
    material_hidden_meshes=0;
}
void chars_draw_effect(Chars *c,int ci,const float *xf,float frame,float alpha)
{ chars_draw_material(c,ci,xf,NULL,0,frame,alpha,NULL); }
void chars_draw_fixed_effect(Chars *c,int ci,const float *xf,float frame,float alpha)
{
    int previous=fixed_effect_scope;fixed_effect_scope=1;
    chars_draw_effect(c,ci,xf,frame,alpha);fixed_effect_scope=previous;
}
#include "char_arrow.inc"
#include "char_soul.inc"
void chars_draw_background(Chars *c,int ci,const float *xf,const float planes[6][4])
{
    if(!planes)return;
    background_planes=planes;chars_draw_material(c,ci,xf,NULL,0,0,1,NULL);
    background_planes=NULL;sceGuEnable(GU_DEPTH_TEST);sceGuDepthMask(GU_FALSE);
}
void chars_draw_one(Chars *c, int ci, float x, float y, float z, float yaw, int motion, float frame)
{
    if (ci < 0 || ci >= (int)c->h->n_chars) return;
    JgcChar *ch = &c->chars[ci]; int nm = (int)ch->nmotions; int mi = nm > 0 ? ch->motion0 + ((motion % nm) + nm) % nm : -1;   /* nm == 0: rest pose (static banks such as the garage) */
    int scoped=actor_scope_bank==c && !event_actor_material;
    if(scoped){if(!actor_scope_open){state_begin(1);cur_tex=-1;actor_scope_open=1;}else fade_blend();}
    else {actor_scope_break();state_begin(1);cur_tex=-1;}
    draw_posed(c, ci, x, y, z, yaw, mi, frame, -1, 0.f, 0.f, -1, 0.f, 0.f);
    if(!scoped)state_end();
}
void chars_draw_one_faded(Chars *c,int ci,float x,float y,float z,float yaw,int motion,float frame,float opacity)
{
    if(opacity>=1.f){chars_draw_one(c,ci,x,y,z,yaw,motion,frame);return;}
    if(!(opacity>0.f) || ci<0 || ci>=(int)c->h->n_chars)return;
    chars_fade_begin(opacity);chars_draw_one(c,ci,x,y,z,yaw,motion,frame);chars_fade_end();
}
void chars_draw_one_blend(Chars *c, int ci, float x, float y, float z, float yaw,
                         int motion, float frame, int motion2, float frame2, float weight,
                         int overlay, float overlay_frame, float overlay_weight)
{
    if (ci<0 || ci>=(int)c->h->n_chars) return;
    JgcChar *ch=&c->chars[ci]; int nm=(int)ch->nmotions;
    int mi=nm>0 ? ch->motion0+((motion%nm)+nm)%nm : -1;
    int mi2=nm>0 && motion2>=0 ? (int)ch->motion0+motion2%nm : -1;
    int oi=nm>0 && overlay>=0 ? (int)ch->motion0+overlay%nm : -1;
    actor_scope_break();state_begin(1); cur_tex=-1;
    draw_posed(c,ci,x,y,z,yaw,mi,frame,mi2,frame2,weight,oi,overlay_frame,overlay_weight); state_end();
}
/* draw with an explicit root matrix (row-major 4x4 as used by draw_posed): translate * rotations * scale, e.g. the police cordon effects */
void chars_draw_one_xf(Chars *c, int ci, const float *xf, int motion, float frame) { g_xf = xf; chars_draw_one(c, ci, 0.f, 0.f, 0.f, 0.f, motion, frame); g_xf = 0; }
void chars_draw_one_rest(Chars *c,int ci,const float *xf)
{
    if((unsigned)ci>=c->h->n_chars)return;
    actor_scope_break();g_xf=xf;state_begin(1);cur_tex=-1;
    draw_posed(c,ci,0,0,0,0,-1,0,-1,0,0,-1,0,0);
    state_end();g_xf=NULL;
}
void chars_pickups_begin(void){chars_actor_scope_end();pickup_scope=1;}
void chars_pickups_end(void){chars_actor_scope_end();pickup_scope=0;}
void chars_draw_pickup(Chars *c,int ci,const float xf[16],float frame,int rest)
{
    if(!c || !c->h || (unsigned)ci>=c->h->n_chars)return;
    const JgcChar *ch=c->chars+ci;
    if(!pickup_scope || event_actor_material || c==final_floor_bank || c->vert_stride<28 ||
       ch->nbones!=1 || c->bones[ch->bone0].parent>=0 || c->motion_owner) {
        chars_actor_scope_end();
        if(rest)chars_draw_one_rest(c,ci,xf);else chars_draw_one_xf(c,ci,xf,0,frame);
        return;
    }
    if(actor_scope_bank!=c)chars_actor_scope_begin(c);
    if(!actor_scope_open) {
        state_begin(1);cur_tex=-1;actor_scope_open=1;
        pickup_state=(PoseBatchState){.texture_on=-1,.cull_on=-1,.front_face=-1};
    } else fade_blend();
    g_xf=xf;pickup_draw_active=1;
    int mi=!rest && ch->nmotions ? (int)ch->motion0:-1;
    draw_posed(c,ci,0,0,0,0,mi,rest ? 0:frame,-1,0,0,-1,0,0);
    pickup_draw_active=0;g_xf=NULL;
}
void chars_draw_one_xf_blend(Chars *c,int ci,const float *xf,int motion,float frame,
                           int motion2,float frame2,float weight,int overlay,float overlay_frame,float overlay_weight)
{
    g_xf=xf;
    chars_draw_one_blend(c,ci,0.f,0.f,0.f,0.f,motion,frame,motion2,frame2,weight,overlay,overlay_frame,overlay_weight);
    g_xf=0;
}
void chars_pose_batch_begin(Chars *c)
{actor_scope_break();state_begin(1);cur_tex=-1;pose_batch_bank=c;
 pose_batch_state=(PoseBatchState){.texture_on=-1,.cull_on=-1,.front_face=-1};}
void chars_pose_batch_end(void)
{state_end();pose_batch_bank=NULL;cur_tex=-1;}
void chars_draw_one_pose(Chars *c,int ci,const float *xf,const CharPose *pose,
                         int overlay,float overlay_frame,float overlay_weight)
{
    g_pose=pose;g_xf=xf;
    if(pose_batch_bank==c && overlay<0) {
        if((unsigned)ci<c->h->n_chars)draw_posed(c,ci,0,0,0,0,-1,0,-1,0,0,-1,0,0);
    } else chars_draw_one_blend(c,ci,0.f,0.f,0.f,0.f,0,0.f,-1,0.f,0.f,overlay,overlay_frame,overlay_weight);
    g_pose=0;g_xf=0;
}

void chars_draw_event_actor(Chars *c,int ci,const float *xf,const CharPose *pose)
{
    event_actor_material=1;
    chars_draw_one_pose(c,ci,xf,pose,-1,0,0);
    event_actor_material=0;
    sceGuDepthMask(GU_FALSE);sceGuDisable(GU_BLEND);
}
void chars_draw_movie_actor(Chars *c,int ci,const float *xf,const CharPose *pose,const float guard[6][4])
{
    movie_cel_guard=guard;
    chars_draw_one_pose(c,ci,xf,pose,-1,0,0);
    movie_cel_guard=NULL;
}
void chars_draw_vehicle(Chars *c,int ci,const float *xf,int motion,float frame)
{
    event_actor_material=1;
    chars_draw_one_xf(c,ci,xf,motion,frame);
    event_actor_material=0;
    sceGuDepthMask(GU_FALSE);sceGuDisable(GU_BLEND);
}

void chars_free(Chars *c)
{gfx_wait_idle();
    chars_free_source_pages(c);
    title_forget(c);
    if(final_floor_bank==c)chars_final_floor_clip(NULL,NULL);
    if(static_cache_bank==c)static_cache_release();
    final_indexed_forget(c);
    chars_pose_forget();
    forget_packets(c);
    forget_lod(c);
    owner_storage_bytes-=c->batch_owner_bytes;free(c->batch_owner_offsets);
    release_char_pages(c);
    chars_free_lighting(c);free(c->lighting_source);free(c->render_radius);free(c->motion_radius);free(c->texture_data);free(c->motion_data);free(c->index_data);free(c->vertex_data);free(c->base);memset(c,0,sizeof *c);
}
#include "char_material_merge.inc"
#include "char_grind_static.inc"
