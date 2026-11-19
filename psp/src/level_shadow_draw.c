#include "level_shadow_draw.h"
#include "shadow_clip.h"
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
typedef struct {float (*v)[3];uint16_t *ix;unsigned count,player;} ShadowPacket;
/* At most 512 city placements plus 16 complete 20-node PLAY proxies.
   Clipped triangles are batched per mesh, not turned into GU calls. */
static ShadowPacket packets[1024];static unsigned packet_count;
static ShadowClip clip;
static float camera[16],screen_lens[2];
/* The ME packet is already in the camera space in which it was built. */
static const float identity4x4[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
/* City, actor capture camera, and one root-motion correction per actor. */
static float replay_view[SHADOW_FRAME_ACTORS+2][16];
static LevelShadowProfile work,total;
static unsigned prepare_started;
static unsigned receivers,active_city,receiver_marked;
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
void level_shadow_draw_frame(const float view[16],const float projection[16])
{
    screen_lens[0]=screen_lens[1]=0;
    if(projection && projection[0]>0 && projection[5]>0 && projection[14]==-1 &&
       projection[1]==0 && projection[2]==0 && projection[3]==0 && projection[4]==0 &&
       projection[6]==0 && projection[7]==0 && projection[12]==0 && projection[13]==0 && projection[15]==0) {
        screen_lens[0]=projection[0];screen_lens[1]=projection[5];
    }
    memcpy(camera,view,64);memcpy(replay_view[0],identity4x4,64);memset(&work,0,sizeof work);
    packet_count=receivers=active_city=receiver_marked=0;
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
/* These vertices were clipped in their capture camera. The GE applies
   current_view * inverse(capture_view) before projecting them again. */
static void replay_camera(float base[16],const float source_view[16])
{
    memcpy(base,identity4x4,sizeof identity4x4);
    if(!source_view || !memcmp(camera,source_view,sizeof camera))return;
    for(unsigned r=0;r<3;r++) {
        const float *a=camera+4*r;
        float *row=base+4*r;
        for(unsigned c=0;c<3;c++) {
            const float *b=source_view+4*c;
            row[c]=a[0]*b[0]+a[1]*b[1]+a[2]*b[2];
        }
        row[3]=a[3]-(row[0]*source_view[3]+row[1]*source_view[7]+row[2]*source_view[11]);
    }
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
static float ge_matrix_value(float v)
{
    uint32_t bits;memcpy(&bits,&v,sizeof bits);bits&=0xffffff00u;memcpy(&v,&bits,sizeof v);return v;
}
static void replay_screen_planes(float planes[4][5],const float view[16])
{
    for(unsigned i=0;i<4;i++)planes[i][4]=.125f;
    for(unsigned k=0;k<4;k++) {
        float w=-1.02f*ge_matrix_value(view[8+k]);
        for(unsigned axis=0;axis<2;axis++) {
            float v=ge_matrix_value(screen_lens[axis])*ge_matrix_value(view[axis*4+k]);
            planes[2*axis][k]=w+v;planes[2*axis+1][k]=w-v;
            /* Bound dot-product roundoff on every signed 16-bit box,
               including cancellation between view and projection terms. */
            float error=32.f*FLT_EPSILON*(fabsf(w)+fabsf(v))*(k<3?32768.f:1.f);
            planes[2*axis][4]+=error;planes[2*axis+1][4]+=error;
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
static void replay_packets(const ShadowPacketView *out,const unsigned transform[SHADOW_FRAME_ACTORS+1],
                           unsigned caster_mask,const unsigned city_sectors[4])
{
    float (*vertices)[3]=NULL;
    uint16_t *indices=NULL;
    unsigned previous_caster=0,plane_transform=~0u;
    float planes[4][5];
    for(unsigned i=0;i<out->count;i++) {
        ShadowFrameRange r=out->range[i];
        if(!(caster_mask&(1u<<r.caster)))continue;
        if(!r.caster && city_sectors && !(city_sectors[r.sector/32]&(1u<<(r.sector%32))))continue;
        if(!r.caster)active_city=1;
        unsigned transform_index=r.caster ? transform[r.caster]:0;
        if(screen_lens[0] && r.box[0][0]<r.box[1][0]) {
            if(plane_transform!=transform_index) {
                replay_screen_planes(planes,replay_view[transform_index]);
                plane_transform=transform_index;
            }
            if(range_outside(r.box,planes)){work.offscreen_triangles+=r.count/3;continue;}
        }
        if(!vertices) {
            vertices=sceGuGetMemory(out->nv*sizeof *vertices);
            indices=sceGuGetMemory(out->ni*sizeof *indices);
            memcpy(vertices,out->vertices,out->nv*sizeof *vertices);
            memcpy(indices,out->indices,out->ni*sizeof *indices);
            work.bytes+=out->nv*sizeof *vertices+((out->ni*sizeof *indices+3)&~3u);
            work.clipped_triangles+=out->clipped;
        }
        unsigned player=r.caster ? 1+transform_index:0;
        work.triangles+=r.count/3;
        /* City and actor captures can come from different frames. Once the
           visible city prefix is known, adjacent pieces of a skater can
           share face passes within the 127-triangle stencil headroom. */
        if(player && r.caster==previous_caster && work.triangles<=127 &&
           packets[packet_count-1].ix+packets[packet_count-1].count==indices+r.first)
            packets[packet_count-1].count+=r.count;
        else packets[packet_count++]=(ShadowPacket){vertices,indices+r.first,r.count,player};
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
        replay_packets(&display->city,transform,1u,display->city_sector_mask);
    }
    if(display->actors.count) {
        replay_camera(replay_view[1],display->actor_view);
        unsigned base=memcmp(replay_view[0],replay_view[1],sizeof camera) ? 1:0;
        actor_replay_transforms(transform,base,display->actor_delta,display->caster_mask);
        replay_packets(&display->actors,transform,display->caster_mask&~1u,NULL);
    }
}

void level_shadow_draw_replay(const ShadowPacketView *out,const float source_view[16],
                              const float actor_delta[SHADOW_FRAME_ACTORS][3],unsigned caster_mask)
{
    if(!out || !out->count || !caster_mask)return;
    unsigned transform[SHADOW_FRAME_ACTORS+1]={0};
    replay_camera(replay_view[0],source_view);
    actor_replay_transforms(transform,0,actor_delta,caster_mask);
    replay_packets(out,transform,caster_mask,NULL);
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
    p->v=sceGuGetMemory(c->count*12);p->ix=NULL;p->count=c->count;p->player=c->player;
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
    ShadowPacket *p=packets+packet_count++;p->player=c->clipped.player;p->count=n;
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
    ShadowPacket *p=packets+packet_count;p->player=player!=NULL;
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
    if(packet_count!=first){if(player)work.player_meshes++;else {work.city_meshes++;active_city=1;}}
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
static void draw_volumes(int actors)
{
    unsigned transform=0,indices=0;
    for(unsigned i=0;i<packet_count;i++) {
        const ShadowPacket *p=packets+i;if(actors&&p->player)continue;
        unsigned next=p->player ? p->player-1:0;
        if(next!=transform){transform=next;matrix(GU_VIEW,replay_view[transform]);}
        int format=GU_VERTEX_32BITF|GU_TRANSFORM_3D|(p->ix?GU_INDEX_16BIT:0);
        sceGuFrontFace(GU_CW);sceGuStencilOp(GU_KEEP,GU_INCR,GU_KEEP);
        ge_submit_aux(GU_TRIANGLES,format,p->count,p->ix,p->v);
        sceGuFrontFace(GU_CCW);sceGuStencilOp(GU_KEEP,GU_DECR,GU_KEEP);
        ge_submit_aux(GU_TRIANGLES,format,p->count,p->ix,p->v);work.draws+=2;
        indices+=p->count;
    }
    if(actors)work.receiver_triangles+=2*(indices/3);
    else work.world_triangles+=2*(indices/3);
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
void level_shadow_draw_world(void)
{
    level_shadow_draw_actor_end();
    if(!packet_count && !work.offscreen_triangles)return;
    SHADOW_COST_SCOPE(cost,SC_WORLD_SUBMIT);
    unsigned start=shadow_clock();sceGuClearStencil(128);sceGuClear(GU_STENCIL_BUFFER_BIT);work.stencil_clears++;
    if(packet_count){volume_state(0);draw_volumes(0);resolve(128,255);}
    else restore();
    work.submit_us+=shadow_clock()-start;
}
void level_shadow_draw_receivers_begin(void)
{
    if(!active_city)return;
    SHADOW_COST_SCOPE(cost,SC_ACTOR_SUBMIT);
    /* The PSP shares alpha and stencil. Destination-alpha materials can
       inspect this initial value even before the first opaque receiver. */
    receivers=1;sceGuClearStencil(64);sceGuClear(GU_STENCIL_BUFFER_BIT);work.stencil_clears++;
    sceGuDisable(GU_STENCIL_TEST);
}
void level_shadow_draw_receiver(int opaque)
{
    if(!receivers)return;
    if(!opaque){sceGuDisable(GU_STENCIL_TEST);return;}
    receiver_marked=1;
    sceGuEnable(GU_STENCIL_TEST);sceGuStencilFunc(GU_ALWAYS,192,255);sceGuStencilOp(GU_KEEP,GU_KEEP,GU_REPLACE);
}
void level_shadow_draw_receivers_end(void)
{
    if(receivers) {
        SHADOW_COST_SCOPE(cost,SC_ACTOR_SUBMIT);
        unsigned start=shadow_clock();receivers=0;
        if(receiver_marked){volume_state(1);draw_volumes(1);resolve(64,127);}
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
