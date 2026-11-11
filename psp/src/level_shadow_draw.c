#include "level_shadow_draw.h"
#include "shadow_clip.h"
#include "ge_submit.h"
#include "gfx_buffer.h"
#include "diagnostics.h"
#include <pspgu.h>
#include <pspkernel.h>
#include <string.h>
#if JGR_COLOR_16BIT && JGR_LEVEL_SHADOWS
#error Gameplay modifier volumes require the 8888 framebuffer stencil channel
#endif
typedef struct {float (*v)[3];uint16_t *ix;unsigned count,player;} ShadowPacket;
/* At most 512 city placements plus 16 complete 20-node PLAY proxies.
   Clipped triangles are batched per mesh, not turned into GU calls. */
static ShadowPacket packets[1024];static unsigned packet_count;
static ShadowClip clip;
static float camera[16];
static LevelShadowProfile work,total;
static unsigned prepare_started;
static unsigned receivers,active_city,receiver_marked;
#if JGR_FPS_SUMMARY && !JGR_DIAGNOSTICS
static unsigned sample_cadence;
#endif
static unsigned shadow_clock(void)
{
#if JGR_DIAGNOSTICS || JGR_FPS_SUMMARY
    return work.timed_frames?sceKernelGetSystemTimeLow():0;
#else
    return 0;
#endif
}
static void matrix(int type,const float in[16])
{ScePspFMatrix4 m;float *p=(float *)&m;for(unsigned r=0;r<4;r++)for(unsigned c=0;c<4;c++)p[c*4+r]=in[r*4+c];sceGuSetMatrix(type,&m);}
static void identity(void)
{const float m[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};matrix(GU_MODEL,m);matrix(GU_VIEW,m);}
void level_shadow_draw_profile(LevelShadowProfile *out){*out=total;memset(&total,0,sizeof total);}
void level_shadow_draw_begin(const float view[16],const float projection[16])
{
    memcpy(camera,view,64);shadow_clip_setup(&clip,projection);memset(&work,0,sizeof work);
    packet_count=receivers=active_city=receiver_marked=0;
#if JGR_DIAGNOSTICS
    work.timed_frames=1;
#elif JGR_FPS_SUMMARY
    work.timed_frames=!(sample_cadence++&31u);
#endif
    prepare_started=shadow_clock();
}
void level_shadow_draw_prepared(void){work.prepare_us=shadow_clock()-prepare_started;}
/* Clip once into bounded reusable stack scratch. Publishing a full chunk
   costs one extra packet, avoiding the old count-then-repeat clipping pass. */
typedef struct {float vertices[768][3];unsigned count,player;} Clipped;
static void clipped_flush(Clipped *c)
{
    if(!c->count)return;
    if(packet_count==sizeof packets/sizeof *packets){work.overflow++;c->count=0;return;}
    ShadowPacket *p=packets+packet_count++;
    p->v=sceGuGetMemory(c->count*12);p->ix=NULL;p->count=c->count;p->player=c->player;
    memcpy(p->v,c->vertices,c->count*12);work.bytes+=c->count*12;
    work.triangles+=c->count/3;work.clipped_triangles+=c->count/3;c->count=0;
}
static void clipped_triangle(void *opaque,const float t[3][3])
{Clipped *c=opaque;if(c->count==768)clipped_flush(c);memcpy(c->vertices+c->count,t,36);c->count+=3;}
void level_shadow_draw_capture(void *player,const float (*v)[3],unsigned nv,const uint16_t *ix,unsigned ni)
{
    if(!ni)return;
    if(packet_count==sizeof packets/sizeof *packets){work.overflow++;return;}
    if(nv>SHADOW_CITY_MAX_VERTICES){work.overflow++;return;}
    unsigned any=0,all=63,first=packet_count;unsigned char codes[SHADOW_CITY_MAX_VERTICES];
    for(unsigned i=0;i<nv;i++){unsigned code=shadow_clip_code(&clip,v[i]);codes[i]=(unsigned char)code;any|=code;all&=code;}
    if(all)return;
    ShadowPacket *p=packets+packet_count;p->player=player!=NULL;
    if(!any) {
        p->v=sceGuGetMemory(nv*12);p->ix=sceGuGetMemory(ni*2);p->count=ni;
        memcpy(p->v,v,nv*12);memcpy(p->ix,ix,ni*2);work.bytes+=nv*12+((ni*2+3)&~3u);
        packet_count++;work.triangles+=ni/3;
    } else {
        Clipped output;output.count=0;output.player=player!=NULL;
        for(unsigned i=0;i<ni;i+=3) {
            float triangle[3][3];unsigned code[3];
            for(unsigned k=0;k<3;k++){memcpy(triangle[k],v[ix[i+k]],12);code[k]=codes[ix[i+k]];}
            shadow_clip_triangle_codes(&clip,triangle,code,clipped_triangle,&output);
        }
        clipped_flush(&output);
    }
    if(packet_count!=first){if(player)work.player_meshes++;else {work.city_meshes++;active_city=1;}}
}
static void volume_state(int actors)
{
    identity();sceGuDisable(GU_TEXTURE_2D);sceGuDisable(GU_LIGHTING);sceGuDisable(GU_BLEND);sceGuDisable(GU_ALPHA_TEST);
    sceGuEnable(GU_DEPTH_TEST);sceGuDepthMask(GU_TRUE);sceGuDepthFunc(GU_GEQUAL);sceGuDepthOffset(0);
    sceGuEnable(GU_STENCIL_TEST);sceGuEnable(GU_CULL_FACE);
    sceGuStencilFunc(actors?GU_EQUAL:GU_ALWAYS,128,actors?128:255);
    sceGuPixelMask(actors?0x80ffffff:0x00ffffff);
}
static void draw_volumes(int actors)
{
    for(unsigned i=0;i<packet_count;i++) {
        const ShadowPacket *p=packets+i;if(actors&&p->player)continue;
        int format=GU_VERTEX_32BITF|GU_TRANSFORM_3D|(p->ix?GU_INDEX_16BIT:0);
        sceGuFrontFace(GU_CW);sceGuStencilOp(GU_KEEP,GU_INCR,GU_KEEP);
        ge_submit_aux(GU_TRIANGLES,format,p->count,p->ix,p->v);
        sceGuFrontFace(GU_CCW);sceGuStencilOp(GU_KEEP,GU_DECR,GU_KEEP);
        ge_submit_aux(GU_TRIANGLES,format,p->count,p->ix,p->v);work.draws+=2;
    }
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
    ge_submit_aux(GU_SPRITES,GU_VERTEX_32BITF|GU_TRANSFORM_2D,2,NULL,v);work.draws++;restore();
}
void level_shadow_draw_world(void)
{
    if(!packet_count)return;
    unsigned start=shadow_clock();sceGuClearStencil(128);sceGuClear(GU_STENCIL_BUFFER_BIT);
    volume_state(0);draw_volumes(0);resolve(128,255);work.submit_us+=shadow_clock()-start;
}
void level_shadow_draw_receivers_begin(void)
{
    if(!active_city)return;
    receivers=1;sceGuClearStencil(64);sceGuClear(GU_STENCIL_BUFFER_BIT);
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
        unsigned start=shadow_clock();receivers=0;volume_state(1);
        if(receiver_marked){draw_volumes(1);resolve(64,127);}
        else {work.actor_skips++;restore();}
        work.submit_us+=shadow_clock()-start;
    }
    receivers=0;
    total.frames++;total.city_meshes+=work.city_meshes;total.player_meshes+=work.player_meshes;
    total.triangles+=work.triangles;total.clipped_triangles+=work.clipped_triangles;total.draws+=work.draws;
    if(work.bytes>total.bytes)total.bytes=work.bytes;
    total.prepare_us+=work.prepare_us;total.submit_us+=work.submit_us;total.overflow+=work.overflow;
    total.timed_frames+=work.timed_frames;total.actor_skips+=work.actor_skips;
}
