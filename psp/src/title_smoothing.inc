/* Four samples per output pixel. A 512x224 scratch surface is reserved
   during the title replay and returns to the stage allocator on transition.
   Copy the background with nearest sampling before each tile and resolve
   its exact 2x2 samples with linear filtering. */
#include "title_logo.h"
#define TITLE_TARGET_BYTES (BUF_WIDTH*TITLE_TILE_HEIGHT*2u*4u)
#ifndef JGR_TITLE_SUPERSAMPLE
#define JGR_TITLE_SUPERSAMPLE 1
#endif
/* The 8888 render target is resolved by a textured blit, so it also works
   onto 5650 colour buffers; only the back-buffer sampling and the restored
   draw-buffer format follow the colour depth. The host harness is 8888. */
#ifdef JGR_TEST_GFX
#define TITLE_COLOR_BYTES 4u
#define TITLE_BACK_PSM GU_PSM_8888
#else
#define TITLE_COLOR_BYTES GFX_COLOR_BYTES
#define TITLE_BACK_PSM GFX_COLOR_PSM
#endif
static int title_blit_psm=GU_PSM_8888;
void gfx_title_smoothing(int enabled)
{
    gfx_wait_idle();
    unsigned size=sceGeEdramGetSize();
    unsigned first=BUF_WIDTH*SCR_H*(2u*TITLE_COLOR_BYTES+2u);
    title_target=enabled && JGR_TITLE_SUPERSAMPLE && size>=first+TITLE_TARGET_BYTES ?
        (size-TITLE_TARGET_BYTES)&~8191u:0;
}
unsigned gfx_title_tiles(void){return title_target ? 2*((SCR_H+TITLE_TILE_HEIGHT-1)/TITLE_TILE_HEIGHT):1;}

typedef struct {short u,v,x,y,z;} TitleBlitVertex;
static void title_blit(unsigned texture,int sx,int sy,int sw,int sh,
                       int dx,int dy,int dw,int dh,int filter)
{
    gfx_mode2d();
    sceGuDisable(GU_BLEND);sceGuDisable(GU_ALPHA_TEST);
    sceGuDisable(GU_STENCIL_TEST);
    sceGuEnable(GU_TEXTURE_2D);
    sceGuTexMode(title_blit_psm,0,0,0);
    /* Only the addressed rows need backing storage. Both source buffers end
       on an eight-row cache-block boundary. */
    sceGuTexImage(0,512,512,BUF_WIDTH,(void *)((uintptr_t)sceGeEdramGetAddr()+texture));
    sceGuTexFunc(GU_TFX_REPLACE,GU_TCC_RGB);
    sceGuTexFilter(filter,filter);sceGuTexWrap(GU_CLAMP,GU_CLAMP);
    sceGuTexScale(1.f,1.f);sceGuTexOffset(0.f,0.f);
    sceGuTexSync();sceGuTexFlush();
    /* Short strips keep the linear render target within the texture cache. */
    int strips=(dw+31)/32;
    TitleBlitVertex *v=sceGuGetMemory(strips*2*sizeof *v);
    for(int i=0;i<strips;i++) {
        int x=i*32,end=x+32<dw ? x+32:dw;
        v[2*i]=(TitleBlitVertex){sx+x*sw/dw,sy,dx+x,dy,0};
        v[2*i+1]=(TitleBlitVertex){sx+end*sw/dw,sy+sh,dx+end,dy+dh,0};
    }
    ge_submit_aux(GU_SPRITES,GU_TEXTURE_16BIT|GU_VERTEX_16BIT|GU_TRANSFORM_2D,strips*2,NULL,v);
}
void gfx_title_region_begin(int x,int y,int width,int height)
{
    if(!title_target){sceGuClear(GU_DEPTH_BUFFER_BIT);return;}
    sceGuTexSync();
    sceGuDrawBufferList(GU_PSM_8888,(void *)(uintptr_t)title_target,BUF_WIDTH);
    title_blit_psm=TITLE_BACK_PSM; /* the back buffer is the source */
    sceGuScissor(0,0,2*width,2*height);
    title_blit((unsigned)(uintptr_t)draw_buffer,x,y,width,height,
               0,0,2*width,2*height,GU_NEAREST);
    gfx_mode3d();sceGuClear(GU_DEPTH_BUFFER_BIT);
    sceGuOffset(2048-SCR_W+2*x,2048-SCR_H+2*y);
    sceGuViewport(2048,2048,SCR_W*2,SCR_H*2);
}
void gfx_title_region_end(int x,int y,int width,int height)
{
    if(!title_target)return;
    sceGuTexSync();
    sceGuDrawBufferList(TITLE_BACK_PSM,draw_buffer,BUF_WIDTH);
    sceGuOffset(2048-SCR_W/2,2048-SCR_H/2);
    sceGuViewport(2048,2048,SCR_W,SCR_H);
    title_blit_psm=GU_PSM_8888; /* the 8888 render target is the source */
    sceGuScissor(0,0,SCR_W,SCR_H);
    title_blit(title_target,0,0,2*width,2*height,x,y,width,height,GU_LINEAR);
    gfx_mode3d();
}

static int title_tile_height(int y)
{return y+TITLE_TILE_HEIGHT<=SCR_H ? TITLE_TILE_HEIGHT:SCR_H-y;}
void gfx_title_tile_begin(unsigned tile)
{
    int y=(tile>>1)*TITLE_TILE_HEIGHT;
    gfx_title_region_begin((tile&1)*(SCR_W/2),y,SCR_W/2,title_tile_height(y));
}
void gfx_title_tile_end(unsigned tile)
{
    int y=(tile>>1)*TITLE_TILE_HEIGHT;
    gfx_title_region_end((tile&1)*(SCR_W/2),y,SCR_W/2,title_tile_height(y));
}
