#include "savings_probe.h"
#include "view_probe.h"
/* The world owns depth until resolve; HUD 3D passes start with fresh depth.
   Reuse that dead buffer as the resolve source. No third framebuffer, heap
   allocation, texture eviction, CPU readback, or additional frame fence.
   Keep this pass before every HUD draw, including HUD models. */
static unsigned world_quarters=JGR_WORLD_RESOLUTION;
static unsigned world_width=SCR_W,world_height=SCR_H;
static unsigned world_resolved=1,world_probe_viewport;
void gfx_world_resolution(unsigned quarters)
{world_quarters=quarters>=2 && quarters<=4 ? quarters:4;}
static void world_viewport(unsigned width,unsigned height)
{
    sceGuOffset(2048-width/2,2048-height/2);
    sceGuViewport(2048,2048,width,height);
    sceGuScissor(0,0,width,height);
}
void gfx_world_begin(int enabled)
{
    /* 8888 targets cannot borrow a 16-bit depth allocation at 75% size.
       Keep that reference build native rather than overwrite texture pins. */
    unsigned q=enabled && JGR_COLOR_16BIT ? world_quarters:4;
    unsigned probe=savings_probe_world_quarters();
    if(view_probe_mode()==VIEW_HALF_VIEWPORT)probe=2;
    world_probe_viewport=enabled && probe<4;
    if(world_probe_viewport)q=probe;
    world_width=SCR_W*q/4;world_height=SCR_H*q/4;
    world_resolved=q==4;
    world_viewport(world_width,world_height);
}
void gfx_world_dimensions(unsigned out[2])
{out[0]=world_width;out[1]=world_height;}
typedef struct {short u,v,x,y,z;} WorldBlitVertex;
void gfx_world_resolve(void)
{
    unsigned w=world_width,h=world_height;
    if(world_probe_viewport) {
        /* Diagnostic only: render the same scene into a smaller viewport.
           No 32-bit copy into the 16-bit depth buffer and no resolve cost
           contaminates this raster-load control. HUD remains full size. */
        world_viewport(SCR_W,SCR_H);world_probe_viewport=0;world_resolved=1;return;
    }
    if(world_resolved)return;
    unsigned char *vram=sceGeEdramGetAddr();
    void *source=vram+(uintptr_t)draw_buffer;
    void *scratch=vram+2u*BUF_WIDTH*SCR_H*GFX_COLOR_BYTES;
    sceGuCopyImage(GU_PSM_5650,0,0,w,h,BUF_WIDTH,source,0,0,BUF_WIDTH,scratch);
    /* Linear filtering reaches one texel beyond the right/bottom edges.
       Texture declarations are power-of-two, so repeat the actual image
       edge rather than sample the unused depth bytes in that padding. */
    sceGuCopyImage(GU_PSM_5650,w-1,0,1,h,BUF_WIDTH,source,w,0,BUF_WIDTH,scratch);
    sceGuCopyImage(GU_PSM_5650,0,h-1,w,1,BUF_WIDTH,source,0,h,BUF_WIDTH,scratch);
    sceGuCopyImage(GU_PSM_5650,w-1,h-1,1,1,BUF_WIDTH,source,w,h,BUF_WIDTH,scratch);
    sceGuTexSync();sceGuTexFlush();
    world_viewport(SCR_W,SCR_H);
    gfx_mode2d();
    sceGuDisable(GU_BLEND);sceGuDisable(GU_ALPHA_TEST);
    sceGuDisable(GU_STENCIL_TEST);sceGuDisable(GU_LIGHTING);
    sceGuDisable(GU_FOG);sceGuDisable(GU_COLOR_TEST);
    sceGuDisable(GU_DITHER);sceGuPixelMask(0);
    sceGuEnable(GU_TEXTURE_2D);
    sceGuTexMode(GU_PSM_5650,0,0,0);
    sceGuTexImage(0,512,256,BUF_WIDTH,scratch);
    sceGuTexFunc(GU_TFX_REPLACE,GU_TCC_RGB);
    sceGuTexFilter(GU_LINEAR,GU_LINEAR);sceGuTexWrap(GU_CLAMP,GU_CLAMP);
    sceGuTexScale(1.f,1.f);sceGuTexOffset(0.f,0.f);
    /* 32 destination pixels keep each linear source strip cache-friendly;
       both supported scales have integral source coordinates at seams. */
    enum {STRIPS=SCR_W/32};
    WorldBlitVertex *v=sceGuGetMemory(STRIPS*2*sizeof *v);
    for(unsigned i=0;i<STRIPS;i++) {
        unsigned x=i*32,end=x+32;
        v[2*i]=(WorldBlitVertex){x*w/SCR_W,0,x,0,0};
        v[2*i+1]=(WorldBlitVertex){end*w/SCR_W,h,end,SCR_H,0};
    }
    ge_submit_aux(GU_SPRITES,GU_TEXTURE_16BIT|GU_VERTEX_16BIT|GU_TRANSFORM_2D,STRIPS*2,NULL,v);
    /* The HUD owns its materials and depth. Restore the renderer's normal
       entry state so even an absent HUD leaves the next frame well-defined. */
    sceGuTexFunc(GU_TFX_MODULATE,GU_TCC_RGBA);
    sceGuTexWrap(GU_REPEAT,GU_REPEAT);
    if(JGR_COLOR_16BIT)sceGuEnable(GU_DITHER);
    gfx_mode3d();
    world_resolved=1;
}
