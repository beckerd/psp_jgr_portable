#include "level_shadow_draw.h"
#include "charanim_scope.h"
#include "shadow_clip.h"
#include "shadow_receiver_depth.h"
#include "shadow_frame_packet.h"
#include "ge_submit.h"
#include "gfx_buffer.h"
#include "diagnostics.h"
#include <pspgu.h>
#include <pspkernel.h>
#include <string.h>
#include <float.h>
#include <math.h>
#if JGR_SHADOW_COST && (JGR_DIAGNOSTICS || JGR_FPS_LOGGING)
#error Shadow cost capture requires DIAGNOSTICS=0 and FPS_LOGGING=0 to isolate its instrumentation
#endif
#if JGR_COLOR_16BIT && JGR_LEVEL_SHADOWS
#error Gameplay modifier volumes require the 8888 framebuffer stencil channel
#endif
/* City uses 0. For actors, 1 + transform selects the held skater's view. */
typedef int16_t ShadowPacketBox[2][3];
typedef struct {float (*v)[3];uint16_t *ix;unsigned count;unsigned player:8,cw_only:12,ccw_only:12;} ShadowPacket;
/* At most 512 city placements plus 16 complete 20-node PLAY proxies.
   Clipped triangles are batched per mesh, not turned into GU calls. */
static ShadowPacket packets[1024];static unsigned packet_count;
static ShadowClip clip;
static float camera[16],screen_lens[2];
/* The two Shibuya sector owners replay the same indices. Both passes still
   update the original saturating stencil in source order. */
static struct {
    const uint16_t *source,*indices[2];
    unsigned count[2];
} shared_windings;
static struct {
    const ShadowStationaryPass *pass[SHADOW_STATIONARY_RANGES];
    unsigned first,count;
} stationary;
static float winding_projection[4];
static int have_winding_projection;
/* The ME packet is already in the camera space in which it was built. */
static const float identity4x4[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
/* City, actor capture camera, and one root-motion correction per actor. */
static float replay_view[SHADOW_FRAME_ACTORS+2][16];
static LevelShadowProfile work,total;
static unsigned prepare_started;
static unsigned receivers,active_city,receiver_marked;
static struct {
    LevelShadowWallPass pass;
    void *context;
    uint32_t active[SHADOW_CITY_MAX_PLACEMENTS/32];
    unsigned cpu_placement,drew,base_stencil;
} walls;
static int mask_requested,mask_reuse;
enum { RECEIVER_BOX_LIMIT=24 };
static float receiver_boxes[RECEIVER_BOX_LIMIT][2][3];
static float receiver_view[12],receiver_error_base;
/* A hint about when to do the work. Each frame uses its own camera and boxes. */
static int defer_receiver_bounds=1;
static struct {
    int enabled,skater,marked,unbounded,defer;
    int left,top,right,bottom;
    ShadowPacketBox *boxes;
    uint32_t closed[(SHADOW_FRAME_PACKETS+31)/32];
    ShadowReceiverDepth depth[RECEIVER_BOX_LIMIT];
    unsigned box_count,depth_count;
    unsigned first,count;
} receiver_region;
/* Reused per actor, never retained by the GU. Each published packet gets
   exactly one arena copy, including the original-order fallback ranges. */
static struct {
    float vertices[640][3];uint16_t indices[3072];
    struct {unsigned first,count;} pieces[32];
    unsigned nv,ni,count,active;
} actor_batch;
static unsigned batch_checked,batch_events;
typedef char ShadowActorBatchBudget[(sizeof actor_batch+sizeof batch_checked+
    sizeof batch_events<=SHADOW_ACTOR_BATCH_BYTES)?1:-1];
#if JGR_FPS_SUMMARY && !JGR_DIAGNOSTICS && !JGR_SHADOW_COST
static unsigned sample_cadence;
#endif
static unsigned shadow_clock(void)
{
#if !JGR_SHADOW_COST && (JGR_DIAGNOSTICS || JGR_FPS_SUMMARY)
    return work.timed_frames?sceKernelGetSystemTimeLow():0;
#else
    return 0;
#endif
}
static void matrix(int type,const float in[16])
{ScePspFMatrix4 m;float *p=(float *)&m;for(unsigned r=0;r<4;r++)for(unsigned c=0;c<4;c++)p[c*4+r]=in[r*4+c];sceGuSetMatrix(type,&m);}
void level_shadow_draw_profile(LevelShadowProfile *out){*out=total;memset(&total,0,sizeof total);}
void level_shadow_submission_counts(unsigned *world,unsigned *actor_receivers)
{*world=work.world_triangles;*actor_receivers=work.receiver_triangles;}
void level_shadow_draw_frame(const float view[16],const float projection[16])
{
    screen_lens[0]=screen_lens[1]=0;
    if(projection && projection[0]>0 && projection[5]>0 && projection[14]==-1 &&
       projection[1]==0 && projection[2]==0 && projection[3]==0 && projection[4]==0 &&
       projection[6]==0 && projection[7]==0 && projection[12]==0 && projection[13]==0 && projection[15]==0) {
        screen_lens[0]=projection[0];screen_lens[1]=projection[5];
    }
    have_winding_projection=shadow_winding_projection(winding_projection,projection);
    memcpy(camera,view,64);memcpy(replay_view[0],identity4x4,64);memset(&work,0,sizeof work);
    packet_count=receivers=active_city=receiver_marked=0;
    memset(&walls,0,sizeof walls);
    walls.cpu_placement=SHADOW_CITY_MAX_PLACEMENTS;
    mask_requested=mask_reuse=0;
    memset(&receiver_region,0,sizeof receiver_region);
    memset(&shared_windings,0,sizeof shared_windings);
    stationary.count=0;
    actor_batch.nv=actor_batch.ni=actor_batch.count=actor_batch.active=0;batch_checked=batch_events=0;
#if JGR_DIAGNOSTICS
    work.timed_frames=1;
#elif JGR_FPS_SUMMARY && !JGR_SHADOW_COST
    work.timed_frames=!(sample_cadence++&31u);
#endif
    prepare_started=shadow_clock();
}
void level_shadow_draw_begin(const float view[16],const float projection[16])
{
    level_shadow_draw_frame(view,projection);
    shadow_clip_setup(&clip,projection);
}
void level_shadow_draw_resume(void){prepare_started=shadow_clock();}
float level_shadow_draw_cpu_projection(const float projection[16])
{
    shadow_clip_frame_setup(&clip,projection);
    return -clip.far_center[2];
}
/* These vertices were clipped in their capture camera. The GE applies
   current_view * inverse(capture_view) before projecting them again. */
static void replay_camera(float base[16],const float source_view[16])
{
    shadow_replay_matrix(base,camera,source_view);
}

static void actor_replay_transforms(unsigned transform[SHADOW_FRAME_ACTORS+1],unsigned base,
                                    const float delta[SHADOW_FRAME_ACTORS][3],unsigned caster_mask)
{
    for(unsigned slot=0;slot<SHADOW_FRAME_ACTORS;slot++) {
        unsigned caster=slot+1;
        transform[caster]=base;
        if(!delta || !(caster_mask&(1u<<caster)))continue;
        const float *d=delta[slot];
        if(!d[0]&&!d[1]&&!d[2])continue;
        unsigned index=slot+2;
        float *view=replay_view[index];
        memcpy(view,replay_view[base],sizeof camera);
        for(unsigned r=0;r<3;r++) {
            const float *a=camera+4*r;
            view[4*r+3]+=a[0]*d[0]+a[1]*d[1]+a[2]*d[2];
        }
        transform[caster]=index;
    }
}

/* Build screen side planes in the held packet's coordinates. Use the same
   float24 matrix coefficients the GE receives and leave two percent around
   the entire viewport for viewport quantization and clipping roundoff. */
static void replay_screen_planes(float planes[4][5],const float view[16],const float limits[4])
{
    for(unsigned side=0;side<4;side++) {
        unsigned axis=side/2;
        float lens=shadow_ge_value(screen_lens[axis]);
        planes[side][4]=.125f;
        for(unsigned k=0;k<4;k++) {
            float w=-limits[side]*shadow_ge_value(view[8+k]);
            float v=lens*shadow_ge_value(view[axis*4+k]);
            planes[side][k]=(side&1)?w-v:w+v;
            /* Bound dot-product roundoff on every signed 16-bit box,
               including cancellation between view and projection terms. */
            float error=32.f*FLT_EPSILON*(fabsf(w)+fabsf(v))*(k<3?32768.f:1.f);
            planes[side][4]+=error;
        }
    }
}
static int range_outside(const int16_t box[2][3],const float planes[4][5])
{
    for(unsigned i=0;i<4;i++) {
        const float *p=planes[i];
        float d=p[3];
        for(unsigned k=0;k<3;k++)d+=p[k]*box[p[k]>0][k];
        if(d< -p[4])return 1;
    }
    return 0;
}
static void wall_placement_active(unsigned placement)
{
    if(placement<SHADOW_CITY_MAX_PLACEMENTS)
        walls.active[placement/32]|=1u<<(placement%32);
}
static void shared_passes(const float (*vertices)[3],const uint16_t *ix,unsigned n,const ShadowCityWindings *cached)
{
    /* Both owners reuse the full stream if this view cannot safely split it. */
    shared_windings.source=ix;
    shared_windings.indices[0]=shared_windings.indices[1]=ix;
    shared_windings.count[0]=shared_windings.count[1]=n;
    if(!have_winding_projection)return;
    int moved=memcmp(replay_view[0],identity4x4,sizeof camera)!=0;
    ShadowCityWindings cuts=*cached;const uint16_t *ordered=ix;
    if(moved || !cuts.valid || memcmp(winding_projection,cuts.projection,sizeof winding_projection)) {
        ShadowWindingJob job;
        if(!shadow_winding_begin(&job,ix,n,winding_projection,moved?replay_view[0]:NULL))return;
        while(!shadow_winding_step(&job,vertices,ix)){}
        if(job.classes[1]+job.classes[2]+2*job.classes[0]<48)return;
        uint16_t *dst=sceGuGetMemory(n*sizeof *dst);shadow_winding_pack(&job,ix,dst,&cuts);
        ordered=dst;work.bytes+=(n*sizeof *dst+3u)&~3u;
    }
    shared_windings.indices[0]=ordered;shared_windings.indices[1]=ordered+cuts.back_first;
    shared_windings.count[0]=cuts.front;shared_windings.count[1]=cuts.back;
}
static const ShadowStationaryWindings *stationary_windings(const ShadowFrameDisplay *display,int trim)
{
    ShadowStationaryWindings *cache=display->city_windings;
    if(!cache || !display->city_order || !receiver_region.enabled || !have_winding_projection ||
       (display->city.screen_lens[0] && !trim) || !display->city_view ||
       memcmp(camera,display->city_view,sizeof camera))return NULL;
    if(!cache->count)memcpy(cache->projection,winding_projection,sizeof winding_projection);
    if(memcmp(cache->projection,winding_projection,sizeof winding_projection))return NULL;
    const ShadowPacketView *city=&display->city;
    if(cache->count>=city->count || cache->count>=SHADOW_STATIONARY_RANGES)return cache;
    /* Amortize the work at a stopped camera. The previous GE frame has
       finished before the CPU reorders and publishes this range.
       A moving camera can still draw every triangle in each original pass. */
    unsigned slot=cache->count++;
    const ShadowFrameRange *r=city->range+slot;
    ShadowStationaryPass *pass=cache->pass+slot;
    pass->valid=0;
    /* Only reorder the prefix common to all replay tiers. The camera can
       reuse either of the two excluded tails on subsequent frames. */
    unsigned count=r->count-shadow_tail_indices(r,trim);
    if(r->shared_city || r->caster || count<24 || count>3*SHADOW_WINDING_LIMIT)return cache;
    uint16_t *source=display->city_order+r->first;
    ShadowWindingJob job;
    if(!shadow_winding_begin(&job,source,count,winding_projection,NULL))return cache;
    while(!shadow_winding_step(&job,city->vertices,source)){}
    if(job.classes[1]+job.classes[2]+2*job.classes[0]<12)return cache;
    uint16_t ordered[3*SHADOW_WINDING_LIMIT];
    ShadowCityWindings cuts;
    shadow_winding_pack(&job,source,ordered,&cuts);
    /* Leave the motion-qualified tail intact for the next camera. */
    memcpy(source,ordered,count*sizeof *source);
#ifdef __PSP__
    /* A direct GE draw can read this retained index order. Publish the
       partial cache lines at either end of the edit as well. */
    uintptr_t first=(uintptr_t)source&~(uintptr_t)63u;
    uintptr_t end=((uintptr_t)(source+count)+63u)&~(uintptr_t)63u;
    sceKernelDcacheWritebackRange((void *)first,end-first);
#endif
    *pass=(ShadowStationaryPass){cuts.front,cuts.back_first,cuts.back,1};
    return cache;
}
static void replay_packets(const ShadowPacketView *out,const unsigned transform[SHADOW_FRAME_ACTORS+1],
                           unsigned caster_mask,const unsigned city_sectors[4],const ShadowStationaryWindings *windings,int trim,int pinned)
{
    float (*vertices)[3]=NULL;
    uint16_t *indices=NULL;
    unsigned first=packet_count;
    int collect_boxes=(caster_mask&1) && receiver_region.enabled && !receiver_region.unbounded && !receiver_region.boxes;
    unsigned previous_caster=0,plane_transform=~0u,skater_transform=~0u;
    int capture_view=0,guarded_view=0;
    float planes[4][5];
    for(unsigned i=0;i<out->count;i++) {
        ShadowFrameRange r=out->range[i];
        if(!(caster_mask&(1u<<r.caster)))continue;
        if(!r.caster && city_sectors && !(city_sectors[r.sector/32]&(1u<<(r.sector%32))))continue;
        if(!r.caster)active_city=1;
        unsigned excluded=shadow_tail_indices(&r,trim);
        if(excluded) {
            r.count-=excluded;work.offscreen_triangles+=excluded/3;
            if(!r.count)continue;
        }
        unsigned transform_index=r.caster ? transform[r.caster]:0;
        unsigned cw=0,ccw=0;
        if(r.caster && have_winding_projection && (r.actor.cw_only || r.actor.ccw_only || r.outside[1])) {
            if(skater_transform!=transform_index) {
                const float *view=replay_view[transform_index];
                guarded_view=shadow_screen_replay_tier(out->windings.projection,winding_projection,view);
                capture_view=guarded_view && !memcmp(view,identity4x4,sizeof camera) &&
                    !memcmp(winding_projection,out->windings.projection,sizeof winding_projection);
                skater_transform=transform_index;
            }
            if(guarded_view){unsigned n=shadow_tail_indices(&r,guarded_view);r.count-=n;work.offscreen_triangles+=n/3;}
            if(!r.count)continue;
            if(capture_view){cw=r.actor.cw_only*3u;ccw=r.actor.ccw_only*3u;}
        }
        if(screen_lens[0] && r.box[0][0]<r.box[1][0]) {
            if(plane_transform!=transform_index) {
                static const float full_view[4]={1.02f,1.02f,1.02f,1.02f};
                replay_screen_planes(planes,replay_view[transform_index],full_view);
                plane_transform=transform_index;
            }
            if(range_outside(r.box,planes)){work.offscreen_triangles+=r.count/3;continue;}
        }
        if(!r.caster)wall_placement_active(r.placement);
        if(!vertices && pinned) {
            /* Captured packet entries below are read-only after import. */
            vertices=(float (*)[3])out->vertices;indices=(uint16_t *)out->indices;
            work.clipped_triangles+=out->clipped;
        } else if(!vertices) {
            vertices=sceGuGetMemory(out->nv*sizeof *vertices);
            indices=sceGuGetMemory(out->ni*sizeof *indices);
            memcpy(vertices,out->vertices,out->nv*sizeof *vertices);
            memcpy(indices,out->indices,out->ni*sizeof *indices);
            work.bytes+=out->nv*sizeof *vertices+((out->ni*sizeof *indices+3)&~3u);
            work.clipped_triangles+=out->clipped;
        }
        if(r.shared_city && !shared_windings.source)
            shared_passes(out->vertices,indices+r.first,r.count,&out->windings);
        unsigned player=r.caster ? 1+transform_index:0;
        work.triangles+=r.count/3;
        /* City and actor captures can come from different frames. Once the
           visible city prefix is known, adjacent pieces of a skater can
           share face passes within the 127-triangle stencil headroom. */
        if(player && !cw && !ccw && r.caster==previous_caster && work.triangles<=127 &&
           !packets[packet_count-1].cw_only && !packets[packet_count-1].ccw_only &&
           packets[packet_count-1].ix+packets[packet_count-1].count==indices+r.first)
            packets[packet_count-1].count+=r.count;
        else {
            if(windings && i<windings->count) {
                unsigned slot=packet_count-first;
                stationary.pass[slot]=windings->pass+i;
                stationary.first=first;stationary.count=slot+1;
            }
            if(!player && collect_boxes) {
                if(!receiver_region.boxes) {
                    unsigned bytes=out->count*sizeof(ShadowPacketBox);
                    receiver_region.boxes=sceGuGetMemory(bytes);
                    receiver_region.first=first;
                    work.bytes+=bytes;
                }
                unsigned slot=packet_count-first;
                memcpy(receiver_region.boxes[slot],r.box,sizeof r.box);
                if(r.closed && out->range[i].count<=126*3)
                    receiver_region.closed[slot/32]|=1u<<(slot%32);
                receiver_region.count=slot+1;
            }
            packets[packet_count++]=(ShadowPacket){vertices,indices+r.first,r.count,player,cw,ccw};
        }
        previous_caster=r.caster;
        if(player)work.player_meshes+=r.pieces;
        else work.city_meshes++;
    }
}

void level_shadow_draw_display(const ShadowFrameDisplay *display)
{
    unsigned transform[SHADOW_FRAME_ACTORS+1]={0};
    if(display->city.count) {
        replay_camera(replay_view[0],display->city_view);
        int trim=receiver_region.enabled && have_winding_projection ?
                 shadow_screen_replay_tier(display->city.screen_lens,winding_projection,replay_view[0]):0;
        replay_packets(&display->city,transform,1u,display->city_sector_mask,stationary_windings(display,trim),trim,display->ge_pinned);
    }
    if(display->actors.count) {
        replay_camera(replay_view[1],display->actor_view);
        unsigned base=memcmp(replay_view[0],replay_view[1],sizeof camera) ? 1:0;
        actor_replay_transforms(transform,base,display->actor_delta,display->caster_mask);
        replay_packets(&display->actors,transform,display->caster_mask&~1u,NULL,NULL,0,display->ge_pinned);
    }
}

void level_shadow_draw_replay(const ShadowPacketView *out,const float source_view[16],
                              const float actor_delta[SHADOW_FRAME_ACTORS][3],unsigned caster_mask)
{
    if(!out || !out->count || !caster_mask)return;
    unsigned transform[SHADOW_FRAME_ACTORS+1]={0};
    replay_camera(replay_view[0],source_view);
    actor_replay_transforms(transform,0,actor_delta,caster_mask);
    replay_packets(out,transform,caster_mask,NULL,NULL,0,0);
}
void level_shadow_draw_import(const ShadowFramePackets *out)
{
    if(!out)return;
    if(out->city_indices || out->city_vertices) {
        ShadowFrameDisplay display={.city=shadow_city_packet_view(out),.actors=shadow_actor_packet_view(out),
            .caster_mask=~0u,.city_sector_mask={~0u,~0u,~0u,~0u}};
        level_shadow_draw_display(&display);
        return;
    }
    ShadowPacketView mesh=shadow_packet_view(out);
    level_shadow_draw_replay(&mesh,NULL,NULL,~0u);
}
static void actor_batch_flush(void)
{
    if(!actor_batch.count)return;
    SHADOW_COST_SCOPE(cost,SC_PLAYER_PACKET);
    unsigned merged=0,events=0;
    if(actor_batch.count>1) {
        /* World stencil starts at 128. Each triangle can affect a pixel
           at most once per face pass. At most 127 triangles across the
           entire prefix cannot clamp its 8-bit counter, so reordered
           face passes commute exactly, regardless of winding, overlap,
           projection or receiver depth. Actor receivers exclude every
           player packet. Once the bound is exhausted, keep piece order. */
        while(batch_checked<packet_count && batch_events<128) {
            const ShadowPacket *p=packets+batch_checked++;
            batch_events+=p->count/3;
        }
        if(batch_events<128)for(unsigned i=0;i<actor_batch.count;i++) {
            unsigned n=actor_batch.pieces[i].count/3;
            if(n>127-batch_events-events)break;
            events+=n;merged++;
        }
        if(merged<2)merged=0;
    }
    unsigned needed=actor_batch.count-(merged?merged-1:0);
    unsigned remaining=sizeof packets/sizeof *packets-packet_count;
    if(!remaining){work.overflow++;actor_batch.nv=actor_batch.ni=actor_batch.count=0;return;}
    /* Keep the same prefix when the global packet limit is reached. */
    unsigned pieces=actor_batch.count;
    if(needed>remaining){work.overflow++;pieces=remaining+(merged?merged-1:0);}
    unsigned count=actor_batch.pieces[pieces-1].first+actor_batch.pieces[pieces-1].count;
    float (*v)[3]=sceGuGetMemory(actor_batch.nv*12);
    uint16_t *ix=sceGuGetMemory(count*2);
    memcpy(v,actor_batch.vertices,actor_batch.nv*12);
    memcpy(ix,actor_batch.indices,count*2);
    work.bytes+=actor_batch.nv*12+((count*2+3)&~3u);
    work.player_meshes+=pieces;work.triangles+=count/3;
    if(merged) {
        unsigned n=actor_batch.pieces[merged-1].first+actor_batch.pieces[merged-1].count;
        packets[packet_count++]=(ShadowPacket){v,ix,n,1};
        batch_checked=packet_count;batch_events+=events;
    }
    for(unsigned i=merged;i<pieces;i++)
        packets[packet_count++]=(ShadowPacket){v,ix+actor_batch.pieces[i].first,actor_batch.pieces[i].count,1};
    actor_batch.nv=actor_batch.ni=actor_batch.count=0;
}
void level_shadow_draw_actor_begin(void)
{
    actor_batch_flush();
    /* City-heavy views and later actors may already consume the bound.
       Their ordinary capture avoids staging and index rebasing entirely. */
    while(batch_checked<packet_count && batch_events<128)
        batch_events+=packets[batch_checked++].count/3;
    actor_batch.active=batch_events<128;
}
void level_shadow_draw_actor_end(void)
{actor_batch_flush();actor_batch.active=0;}
void level_shadow_draw_prepared(void)
{level_shadow_draw_actor_end();work.prepare_us+=shadow_clock()-prepare_started;}
/* Clip once into bounded reusable stack scratch. Publishing a full chunk
   costs one extra packet, avoiding the old count-then-repeat clipping pass. */
typedef struct {float vertices[768][3];unsigned count,player;} Clipped;
static void clipped_flush(Clipped *c)
{
    if(!c->count)return;
    SHADOW_COST_SCOPE(cost,c->player?SC_PLAYER_PACKET:SC_CITY_PACKET);
    if(packet_count==sizeof packets/sizeof *packets){work.overflow++;c->count=0;return;}
    ShadowPacket *p=packets+packet_count++;
    p->cw_only=p->ccw_only=0;p->v=sceGuGetMemory(c->count*12);p->ix=NULL;p->count=c->count;p->player=c->player;
    memcpy(p->v,c->vertices,c->count*12);work.bytes+=c->count*12;
    work.triangles+=c->count/3;work.clipped_triangles+=c->count/3;c->count=0;
}
typedef struct {Clipped clipped;uint16_t indices[768];float (*shared)[3];const float (*source)[3];unsigned nv,count;} Mixed;
static void mixed_flush(Mixed *c)
{
    SHADOW_COST_SCOPE(cost,c->clipped.player?SC_PLAYER_PACKET:SC_CITY_PACKET);
    if(!c->count){clipped_flush(&c->clipped);return;}
    if(packet_count==sizeof packets/sizeof *packets){work.overflow++;c->count=c->clipped.count=0;return;}
    unsigned boundary=c->clipped.count,n=c->count+boundary;
    ShadowPacket *p=packets+packet_count++;p->cw_only=p->ccw_only=0;p->player=c->clipped.player;p->count=n;
    /* One combined indexed packet avoids replaying two packets in both
       stencil passes. Include the NEW boundary indices in the cost test.
       If a chunk has too few interior triangles, expand it in one packet. */
    if(c->count*10>=c->nv*12+boundary*2+192) {
        if(boundary) {
            p->v=sceGuGetMemory((c->nv+boundary)*12);memcpy(p->v,c->source,c->nv*12);
            memcpy(p->v+c->nv,c->clipped.vertices,boundary*12);work.bytes+=(c->nv+boundary)*12;
        }else {
            if(!c->shared){c->shared=sceGuGetMemory(c->nv*12);memcpy(c->shared,c->source,c->nv*12);work.bytes+=c->nv*12;}
            p->v=c->shared;
        }
        p->ix=sceGuGetMemory(n*2);memcpy(p->ix,c->indices,c->count*2);
        for(unsigned i=0;i<boundary;i++)p->ix[c->count+i]=c->nv+i;
        work.bytes+=(n*2+3)&~3u;work.retained_triangles+=c->count/3;work.clipped_triangles+=boundary/3;
    }else {
        p->v=sceGuGetMemory(n*12);p->ix=NULL;
        for(unsigned i=0;i<c->count;i++)memcpy(p->v+i,c->source[c->indices[i]],12);
        memcpy(p->v+c->count,c->clipped.vertices,boundary*12);work.bytes+=n*12;work.clipped_triangles+=n/3;
    }
    work.triangles+=n/3;c->count=c->clipped.count=0;
}
static void mixed_triangle(void *opaque,const float t[3][3])
{Mixed *c=opaque;if(c->clipped.count==768)mixed_flush(c);memcpy(c->clipped.vertices+c->clipped.count,t,36);c->clipped.count+=3;}
void level_shadow_draw_capture(void *player,const float (*v)[3],unsigned nv,const uint16_t *ix,unsigned ni)
{
    if(!ni)return;
    SHADOW_COST_SCOPE(cost,player?SC_PLAYER_CLIP:SC_CITY_CLIP);
    shadow_cost_add(SC_CAPTURE_MESHES,1);shadow_cost_add(SC_CAPTURE_VERTICES,nv);shadow_cost_add(SC_CAPTURE_TRIANGLES,ni/3);
    if(packet_count==sizeof packets/sizeof *packets){work.overflow++;return;}
    if(nv>SHADOW_CITY_MAX_VERTICES){work.overflow++;return;}
    unsigned any=0,all=63,first=packet_count;unsigned char codes[SHADOW_CITY_MAX_VERTICES];
    for(unsigned i=0;i<nv;i++){unsigned code=shadow_clip_code(&clip,v[i]);codes[i]=(unsigned char)code;any|=code;all&=code;}
    if(all)return;
    if(actor_batch.active && player && !any && nv<=640 && ni<=3072) {
        if(nv>640-actor_batch.nv || ni>3072-actor_batch.ni || actor_batch.count==32)
            actor_batch_flush();
        unsigned base=actor_batch.nv,first=actor_batch.ni;
        memcpy(actor_batch.vertices+base,v,nv*12);
        for(unsigned i=0;i<ni;i++)actor_batch.indices[first+i]=(uint16_t)(base+ix[i]);
        actor_batch.pieces[actor_batch.count].first=first;
        actor_batch.pieces[actor_batch.count++].count=ni;
        actor_batch.nv+=nv;actor_batch.ni+=ni;return;
    }
    /* Clipping and unscoped/city captures remain in their exact old order.
       A later compatible actor run can still start a new bounded batch. */
    actor_batch_flush();first=packet_count;
    if(packet_count==sizeof packets/sizeof *packets){work.overflow++;return;}
    ShadowPacket *p=packets+packet_count;p->cw_only=p->ccw_only=0;p->player=player!=NULL;
    if(!any) {
        SHADOW_COST_SCOPE(packet_cost,player?SC_PLAYER_PACKET:SC_CITY_PACKET);
        p->v=sceGuGetMemory(nv*12);p->ix=sceGuGetMemory(ni*2);p->count=ni;
        memcpy(p->v,v,nv*12);memcpy(p->ix,ix,ni*2);work.bytes+=nv*12+((ni*2+3)&~3u);
        packet_count++;work.triangles+=ni/3;
    } else {
        unsigned inside=0,threshold=nv*12+192;
        if(ni*10>=threshold)
            for(unsigned i=0;i<ni && inside*10<threshold;i+=3)
                if(!(codes[ix[i]]|codes[ix[i+1]]|codes[ix[i+2]]))inside+=3;
        /* First reject meshes unable to amortize a shared vertex copy.
           The final chunk test also accounts for boundary index storage. */
        int selective=inside*10>=threshold;
        Mixed output;output.shared=NULL;output.source=v;output.nv=nv;output.count=0;
        output.clipped.count=0;output.clipped.player=player!=NULL;
        unsigned retained_before=work.retained_triangles;
        for(unsigned i=0;i<ni;i+=3) {
            float triangle[3][3];unsigned code[3];
            for(unsigned k=0;k<3;k++)code[k]=codes[ix[i+k]];
            unsigned any=code[0]|code[1]|code[2],all=code[0]&code[1]&code[2];
            if(selective && !any) {
                if(output.count==768)mixed_flush(&output);
                memcpy(output.indices+output.count,ix+i,6);output.count+=3;continue;
            }
            /* Even a side-rejected triangle may contribute a far-plane
               cap. Keep that path; skip only faces with no cap work. */
            if(all && (!(any&32)||(all&32)))continue;
            for(unsigned k=0;k<3;k++)memcpy(triangle[k],v[ix[i+k]],12);
            shadow_clip_triangle_codes(&clip,triangle,code,mixed_triangle,&output);
        }
        mixed_flush(&output);if(work.retained_triangles!=retained_before)work.selective_meshes++;
    }
    if(packet_count!=first){if(player)work.player_meshes++;else {work.city_meshes++;active_city=1;wall_placement_active(walls.cpu_placement);}}
}
void level_shadow_draw_city_placement(unsigned placement){walls.cpu_placement=placement;}
void level_shadow_draw_wall_pass(LevelShadowWallPass pass,void *context){walls.pass=pass;walls.context=context;}
const uint32_t *level_shadow_draw_city_active(void){return walls.active;}

void level_shadow_draw_wall_original_triangles(const float (*vertices)[3],unsigned count)
{
    if(count<3)return;
    ge_submit_aux(GU_TRIANGLES,GU_VERTEX_32BITF|GU_TRANSFORM_3D,count,NULL,vertices);
    work.draws++;work.world_triangles+=count/3;
}

static unsigned wall_stencil(int winding)
{
    if(winding>127)return 255u;
    if(winding< -128)return 0u;
    return (unsigned)(128+winding);
}
static void wall_region(const float (*vertices)[3],const uint16_t *indices,unsigned count,int winding,int primitive)
{
    unsigned bits=walls.base_stencil^wall_stencil(winding);
    if(!bits || count<3)return;
    sceGuPixelMask(0x00ffffffu|((255u^bits)<<24));
    int format=GU_VERTEX_32BITF|GU_TRANSFORM_3D|(indices?GU_INDEX_16BIT:0);
    ge_submit_aux(primitive,format,count,indices,vertices);
    work.draws++;work.world_triangles+=primitive==GU_TRIANGLE_FAN ? count-2:count/3;
}
void level_shadow_draw_wall_region(const float (*vertices)[3],unsigned count,int winding)
{wall_region(vertices,NULL,count,winding,GU_TRIANGLE_FAN);}
void level_shadow_draw_wall_region_triangles(const float (*vertices)[3],unsigned count,int winding)
{wall_region(vertices,NULL,count,winding,GU_TRIANGLES);}
void level_shadow_draw_wall_region_indexed(const float (*vertices)[3],const uint16_t *indices,
                                          unsigned index_count,int winding)
{wall_region(vertices,indices,index_count,winding,GU_TRIANGLES);}
static void wall_xor(LevelShadowWallGeometry regions,void *context)
{
    sceGuDisable(GU_DEPTH_TEST);
    sceGuStencilFunc(GU_ALWAYS,0,255);
    sceGuStencilOp(GU_KEEP,GU_KEEP,GU_INVERT);
    regions(context);
}
void level_shadow_draw_wall(LevelShadowWallGeometry original,LevelShadowWallGeometry regions,
                            void *context,int base_winding,int mixed)
{
    if(!original || (mixed && !regions))return;
    walls.base_stencil=wall_stencil(base_winding);
    if(!walls.drew) {
        matrix(GU_MODEL,identity4x4);matrix(GU_VIEW,camera);
        sceGuDisable(GU_CULL_FACE);
        walls.drew=1;
    }
    /* At an occluder the same polygons invert the same bits twice.
       Only pixels covered by the depth-equal original triangle have the
       first inversion replaced; they finish at the source winding. */
    if(mixed)wall_xor(regions,context);
    sceGuEnable(GU_DEPTH_TEST);sceGuDepthFunc(GU_EQUAL);
    sceGuStencilFunc(GU_ALWAYS,walls.base_stencil,255);
    sceGuStencilOp(GU_KEEP,GU_KEEP,GU_REPLACE);sceGuPixelMask(0x00ffffffu);
    original(context);
    if(mixed)wall_xor(regions,context);
}
static void volume_state(int actors)
{
    matrix(GU_MODEL,identity4x4);matrix(GU_VIEW,replay_view[0]);
    sceGuDisable(GU_TEXTURE_2D);sceGuDisable(GU_LIGHTING);sceGuDisable(GU_BLEND);sceGuDisable(GU_ALPHA_TEST);
    sceGuEnable(GU_DEPTH_TEST);sceGuDepthMask(GU_TRUE);sceGuDepthFunc(GU_GEQUAL);sceGuDepthOffset(0);
    sceGuEnable(GU_STENCIL_TEST);sceGuEnable(GU_CULL_FACE);
    sceGuStencilFunc(actors?GU_EQUAL:GU_ALWAYS,128,actors?128:255);
    sceGuPixelMask(actors?0x80ffffff:0x00ffffff);
}
enum { VOLUMES_ALL,VOLUMES_CITY,VOLUMES_SKATERS };
static void draw_volumes(int actors,const float restrict_planes[4][5],int layer)
{
    unsigned transform=0,indices=0;
    float ge_view[16];
    if(restrict_planes)for(unsigned j=0;j<12;j++)ge_view[j]=shadow_ge_value(replay_view[0][j]);
    for(unsigned i=0;i<packet_count;i++) {
        const ShadowPacket *p=packets+i;
        if((layer==VOLUMES_CITY && p->player) || (layer==VOLUMES_SKATERS && !p->player))continue;
        if(restrict_planes) {
            unsigned slot=i-receiver_region.first;
            const int16_t (*box)[3]=slot<receiver_region.count ? receiver_region.boxes[slot]:NULL;
            if(box && box[0][0]<box[1][0] && range_outside(box,restrict_planes))continue;
            unsigned closed=slot<receiver_region.count && (receiver_region.closed[slot/32]&(1u<<(slot%32)));
            if(!shadow_receiver_range(receiver_region.depth,receiver_region.depth_count,box,ge_view,winding_projection,closed))continue;
        }
        unsigned next=p->player ? p->player-1:0;
        if(next!=transform){transform=next;matrix(GU_VIEW,replay_view[transform]);}
        int format=GU_VERTEX_32BITF|GU_TRANSFORM_3D|(p->ix?GU_INDEX_16BIT:0);
        const ShadowStationaryPass *split=i-stationary.first<stationary.count ? stationary.pass[i-stationary.first]:NULL;
        if(p->cw_only || p->ccw_only || (split && split->valid) || (shared_windings.source && p->ix==shared_windings.source)) {
            const uint16_t *order[2];
            unsigned count[2];
            if(p->cw_only || p->ccw_only) {
                order[0]=p->ix;order[1]=p->ix+p->cw_only;
                count[0]=p->count-p->ccw_only;count[1]=p->count-p->cw_only;
            } else if(split && split->valid) {
                order[0]=p->ix;order[1]=p->ix+split->back_first;
                count[0]=split->front;count[1]=split->back;
            } else {
                order[0]=shared_windings.indices[0];order[1]=shared_windings.indices[1];
                count[0]=shared_windings.count[0];count[1]=shared_windings.count[1];
            }
            for(unsigned pass=0;pass<2;pass++)if(count[pass]) {
                sceGuFrontFace(pass?GU_CCW:GU_CW);sceGuStencilOp(GU_KEEP,pass?GU_DECR:GU_INCR,GU_KEEP);
                ge_submit_aux(GU_TRIANGLES,format,count[pass],order[pass],p->v);
                work.draws++;indices+=count[pass];
            }
            continue;
        }
        sceGuFrontFace(GU_CW);sceGuStencilOp(GU_KEEP,GU_INCR,GU_KEEP);
        ge_submit_aux(GU_TRIANGLES,format,p->count,p->ix,p->v);
        sceGuFrontFace(GU_CCW);sceGuStencilOp(GU_KEEP,GU_DECR,GU_KEEP);
        ge_submit_aux(GU_TRIANGLES,format,p->count,p->ix,p->v);work.draws+=2;
        indices+=2*p->count;
    }
    if(actors)work.receiver_triangles+=indices/3;
    else work.world_triangles+=indices/3;
}
static void restore(void)
{
    sceGuPixelMask(0);sceGuDisable(GU_STENCIL_TEST);sceGuDisable(GU_BLEND);sceGuDisable(GU_ALPHA_TEST);
    sceGuEnable(GU_DEPTH_TEST);sceGuDepthMask(GU_FALSE);sceGuDepthFunc(GU_GEQUAL);
    sceGuFrontFace(GU_CW);sceGuEnable(GU_CULL_FACE);sceGuColor(0xffffffff);
    sceGuBlendFunc(GU_ADD,GU_SRC_ALPHA,GU_ONE_MINUS_SRC_ALPHA,0,0);matrix(GU_VIEW,camera);
    sceGumMatrixMode(GU_MODEL);sceGumLoadIdentity();sceGumUpdateMatrix();
}
static void resolve(unsigned reference,unsigned mask)
{
    float (*v)[3]=sceGuGetMemory(24);v[0][0]=v[0][1]=v[0][2]=v[1][2]=0;v[1][0]=480;v[1][1]=272;
    sceGuDisable(GU_DEPTH_TEST);sceGuDisable(GU_CULL_FACE);sceGuPixelMask(0xff000000);
    sceGuStencilFunc(GU_NOTEQUAL,reference,mask);sceGuStencilOp(GU_KEEP,GU_KEEP,GU_KEEP);
    sceGuEnable(GU_BLEND);sceGuBlendFunc(GU_ADD,GU_FIX,GU_FIX,0,0x808080);sceGuColor(0);
    ge_submit_aux(GU_SPRITES,GU_VERTEX_32BITF|GU_TRANSFORM_2D,2,NULL,v);work.draws++;work.resolve_sprites++;restore();
}
#include "shadow_receiver_mask.inc"
static void clear_shadow_stencil(unsigned baseline)
{
    /* At native 8888 resolution the SDK clears in 32-pixel strips.
       Both stencil passes still initialize all 480 columns. */
    sceGuClearStencil(baseline);
    sceGuClear(GU_STENCIL_BUFFER_BIT|(receiver_region.enabled ? GU_FAST_CLEAR_BIT:0));
    work.stencil_clears++;
}
unsigned level_shadow_draw_world(void)
{
    level_shadow_draw_actor_end();
    if(!packet_count && !work.offscreen_triangles)return 0;
    SHADOW_COST_SCOPE(cost,SC_WORLD_SUBMIT);
    unsigned start=shadow_clock();clear_shadow_stencil(128);
    if(packet_count) {
        volume_state(0);
        if(walls.pass && work.city_meshes) {
            draw_volumes(0,NULL,VOLUMES_CITY);
            walls.pass(walls.context,walls.active);
            if(work.player_meshes) {
                if(walls.drew)volume_state(0);
                draw_volumes(0,NULL,VOLUMES_SKATERS);
            }
        } else draw_volumes(0,NULL,VOLUMES_ALL);
        resolve(128,255);
    }
    else restore();
    work.submit_us+=shadow_clock()-start;
    return (work.city_meshes ? SHADOW_DRAWN_CITY:0) |
           (work.player_meshes ? SHADOW_DRAWN_SKATER:0);
}
int level_shadow_draw_receivers_begin(void)
{
    if(!active_city)return 0;
    SHADOW_COST_SCOPE(cost,SC_ACTOR_SUBMIT);
    /* The PSP shares alpha and stencil. Destination-alpha materials can
       inspect this initial value even before the first opaque receiver. */
    receivers=1;clear_shadow_stencil(64);
    int bound_receivers=receiver_region.enabled && !receiver_region.unbounded;
    if(bound_receivers) {
        receiver_region.defer=defer_receiver_bounds;
        for(unsigned i=0;i<12;i++)receiver_view[i]=shadow_ge_value(camera[i]);
        receiver_error_base=1.f+fabsf(receiver_view[3])+fabsf(receiver_view[7])+fabsf(receiver_view[11]);
    }
    sceGuDisable(GU_STENCIL_TEST);return bound_receivers;
}
void level_shadow_draw_native_view(int bound_receivers)
{
    receiver_region.enabled=have_winding_projection;
    receiver_region.unbounded=!bound_receivers;
    receiver_region.left=480;receiver_region.top=272;
    receiver_region.right=receiver_region.bottom=0;
}
int level_shadow_draw_skater_begin(void)
{
    if(!receivers || !receiver_region.enabled || receiver_region.unbounded)return 0;
    receiver_region.skater=1;receiver_region.marked=0;
    return 1;
}
/* Project the padded animated world box through the GE's float24 camera.
   With positive W throughout a box the eight corners bound its projection.
   A box crossing the eye or missing reliable bounds keeps the full pass. */
static int skater_screen_box(const float box[2][3],int rect[4],float *far_depth)
{
    float low[2]={480,272},high[2]={0,0};*far_depth=0.f;
    const float *m=receiver_view;
    for(unsigned i=0;i<8;i++) {
        float x=box[i&1][0],y=box[(i>>1)&1][1],z=box[i>>2][2],p[3];
        for(unsigned k=0;k<3;k++)p[k]=m[k*4]*x+m[k*4+1]*y+m[k*4+2]*z+m[k*4+3];
        float w=-p[2],error=(receiver_error_base+fabsf(x)+fabsf(y)+fabsf(z))*.00035f;
        if(!(w>4.f*error))return 0;
        if(w+error>*far_depth)*far_depth=w+error;
        for(unsigned k=0;k<2;k++) {
            float half=k?136.f:240.f;
            float focal=half*winding_projection[k],offset=focal*p[k]/w;
            float pixel=half+(k?-offset:offset);
            float pad=3.f+error*(focal+fabsf(offset))/(w-error);
            if(!isfinite(pixel) || !isfinite(pad))return 0;
            if(pixel-pad<low[k])low[k]=pixel-pad;
            if(pixel+pad>high[k])high[k]=pixel+pad;
        }
    }
    for(unsigned k=0;k<2;k++) {
        float size=k?272.f:480.f;
        rect[k]=(int)floorf(fmaxf(0,fminf(size,low[k])));
        rect[k+2]=(int)ceilf(fmaxf(0,fminf(size,high[k]+1.f)));
    }
    return rect[0]<rect[2] && rect[1]<rect[3];
}
static int project_receiver_bounds(const float box[2][3])
{
    int rect[4];float far_depth;
    if(!skater_screen_box(box,rect,&far_depth))return 0;
    ShadowReceiverDepth *r=receiver_region.depth+receiver_region.depth_count++;
    for(unsigned k=0;k<4;k++)r->rect[k]=(int16_t)rect[k];
    r->far_guard=shadow_receiver_far_guard(far_depth,winding_projection[3]);
    if(rect[0]<receiver_region.left)receiver_region.left=rect[0];
    if(rect[1]<receiver_region.top)receiver_region.top=rect[1];
    if(rect[2]>receiver_region.right)receiver_region.right=rect[2];
    if(rect[3]>receiver_region.bottom)receiver_region.bottom=rect[3];
    return receiver_region.left || receiver_region.top || receiver_region.right<480 || receiver_region.bottom<272;
}
void level_shadow_draw_receiver_bounds(const float box[2][3])
{
    if(!receivers || !receiver_region.enabled || receiver_region.skater || receiver_region.unbounded)return;
    if(!box || receiver_region.depth_count==RECEIVER_BOX_LIMIT || receiver_region.box_count==RECEIVER_BOX_LIMIT) {
        receiver_region.unbounded=1;return;
    }
    for(unsigned k=0;k<3;k++) {
        if(!isfinite(box[0][k]) || !isfinite(box[1][k]) || box[0][k]>box[1][k]) {
            receiver_region.unbounded=1;return;
        }
    }
    /* A bounded view can keep projecting as actors arrive. This avoids
       copying boxes and repeating the eye check throughout an ordinary run. */
    if(!receiver_region.defer) {
        if(!project_receiver_bounds(box))receiver_region.unbounded=1;
        return;
    }
    /* This is one of the eight corners the projector would test. If it
       reaches the eye guard, no actor or volume needs projecting this frame. */
    const float *zrow=receiver_view+8;
    float x=box[zrow[0]>0][0],y=box[zrow[1]>0][1],z=box[zrow[2]>0][2];
    float w=-(zrow[0]*x+zrow[1]*y+zrow[2]*z+zrow[3]);
    float error=(receiver_error_base+fabsf(x)+fabsf(y)+fabsf(z))*.00035f;
    if(!(w>4.f*error)){receiver_region.unbounded=1;return;}
    memcpy(receiver_boxes[receiver_region.box_count++],box,sizeof receiver_boxes[0]);
}
void level_shadow_draw_skater_end(const float box[2][3])
{
    if(!receiver_region.skater)return;
    receiver_region.skater=0;
    if(receiver_region.marked)level_shadow_draw_receiver_bounds(box);
}
void level_shadow_draw_receiver(int opaque)
{
    if(!receivers)return;
    if(!opaque){sceGuDisable(GU_STENCIL_TEST);return;}
    if(receiver_region.skater)receiver_region.marked=1;
    else if(opaque!=CHAR_SHADOW_BOUNDED)receiver_region.unbounded=1;
    /* Transparent batches toggle the test. The same marking operation is
       used for every opaque batch until the city volume draws begin. */
    sceGuEnable(GU_STENCIL_TEST);
    if(!receiver_marked) {
        sceGuStencilFunc(GU_ALWAYS,192,255);sceGuStencilOp(GU_KEEP,GU_KEEP,GU_REPLACE);
        receiver_marked=1;
    }
}
void level_shadow_draw_receivers_end(void)
{
    receiver_history.valid=receivers && receiver_marked && mask_requested;
    if(receivers) {
        SHADOW_COST_SCOPE(cost,SC_ACTOR_SUBMIT);
        unsigned start=shadow_clock();receivers=0;
#ifdef __PSP__
        if(receiver_marked && mask_reuse) {
            apply_receiver_mask();
        } else
#endif
        if(receiver_marked) {
            if(receiver_region.enabled && !receiver_region.unbounded && !receiver_region.skater) {
                for(unsigned i=0;i<receiver_region.box_count;i++) {
                    if(!project_receiver_bounds(receiver_boxes[i])){receiver_region.unbounded=1;break;}
                }
            }
            int x=receiver_region.left,y=receiver_region.top;
            int width=receiver_region.right-x,height=receiver_region.bottom-y;
            int limited=receiver_region.enabled && !receiver_region.unbounded && !receiver_region.skater &&
                        width>0 && height>0 && (width<480 || height<272);
            if(receiver_region.enabled)defer_receiver_bounds=!limited;
            float planes[4][5];
            if(limited) {
                /* Keep five pixels of slack in the packet tests. Scissoring
                   also bounds the raster work for partial overlaps. */
                float limits[4]={1.f-(x-5.f)/240.f,(x+width+5.f)/240.f-1.f,
                                 (y+height+5.f)/136.f-1.f,1.f-(y-5.f)/136.f};
                replay_screen_planes(planes,replay_view[0],limits);
                sceGuScissor(x,y,width,height);
            }
            volume_state(1);draw_volumes(1,limited?planes:NULL,VOLUMES_CITY);
            if(limited)sceGuScissor(0,0,480,272);
            /* The resolve tests the low seven bits even on unmarked pixels.
               Keep it fullscreen, including destination-alpha materials. */
            resolve(64,127);
#ifdef __PSP__
            if(mask_requested)capture_receiver_mask();
#endif
        }
        else {work.actor_skips++;restore();}
        work.submit_us+=shadow_clock()-start;
    }
    receivers=0;
    total.frames++;total.city_meshes+=work.city_meshes;total.player_meshes+=work.player_meshes;
    total.triangles+=work.triangles;total.clipped_triangles+=work.clipped_triangles;total.draws+=work.draws;
    if(work.bytes>total.bytes)total.bytes=work.bytes;
    total.offscreen_triangles+=work.offscreen_triangles;
    total.world_triangles+=work.world_triangles;total.receiver_triangles+=work.receiver_triangles;
    total.resolve_sprites+=work.resolve_sprites;total.stencil_clears+=work.stencil_clears;
    total.prepare_us+=work.prepare_us;total.submit_us+=work.submit_us;total.overflow+=work.overflow;
    total.timed_frames+=work.timed_frames;total.actor_skips+=work.actor_skips;
    total.retained_triangles+=work.retained_triangles;total.selective_meshes+=work.selective_meshes;
    shadow_cost_finish();
}
