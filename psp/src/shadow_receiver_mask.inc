/* The receiver pass alone can reuse its last light field. The high stencil
   bit marks opaque receivers anew every frame, so the held texture never
   darkens newly exposed pavement or replaces any actor's color or depth. */
static struct {
    unsigned capture_frame,last_frame,trial;
    int mission,set,valid;
} receiver_history;

void level_shadow_draw_receiver_cadence(unsigned frame,int mission,int set,unsigned trial)
{
    if(!have_winding_projection)return;
    mask_requested=1;
    mask_reuse=receiver_history.valid && frame==receiver_history.last_frame+1 &&
        frame-receiver_history.capture_frame<SHADOW_RECEIVER_REFRESH_FRAMES &&
        mission==receiver_history.mission && set==receiver_history.set && trial==receiver_history.trial;
    receiver_history.last_frame=frame;
    if(mask_reuse) {
        /* This composite needs the current actor stencil but no volume bounds. */
        receiver_region.unbounded=1;
    } else {
        receiver_history.capture_frame=frame;
        receiver_history.mission=mission;receiver_history.set=set;receiver_history.trial=trial;
    }
}

#ifdef __PSP__
#include <pspge.h>
#include "shadow_receiver_extend.h"
#if JGR_VIEW_DIAGNOSTIC
#include "view_probe.h"
#endif
enum { MASK_TILE=60 };
static uint16_t receiver_mask[MASK_HEIGHT][MASK_STRIDE] __attribute__((aligned(64)));
static uint32_t receiver_palette[256] __attribute__((aligned(64)));
static int palette_ready,mask_needs_extension;
typedef struct {short u,v,x,y,z;} ReceiverBlit;
static void receiver_sprite(ReceiverBlit v[2],int u,int v0,int u1,int v1,int x,int y,int w,int h)
{
    v[0]=(ReceiverBlit){u,v0,x,y,0};v[1]=(ReceiverBlit){u1,v1,x+w,y+h,0};
}
static void receiver_texture_state(void)
{
    sceGuEnable(GU_TEXTURE_2D);sceGuDisable(GU_BLEND);sceGuDisable(GU_ALPHA_TEST);
    sceGuDisable(GU_CULL_FACE);sceGuDisable(GU_DEPTH_TEST);sceGuDepthMask(GU_TRUE);
    sceGuTexFilter(GU_NEAREST,GU_NEAREST);sceGuTexWrap(GU_CLAMP,GU_CLAMP);
    sceGuTexFunc(GU_TFX_REPLACE,GU_TCC_RGB);sceGuTexScale(1.f,1.f);sceGuTexOffset(0,0);
    sceGuDisable(GU_LIGHTING);sceGuDisable(GU_COLOR_TEST);
}
static void capture_receiver_mask(void)
{
#if JGR_VIEW_DIAGNOSTIC
    view_probe_receiver_work(VIEW_RECEIVER_CAPTURE);
#endif
    if(!palette_ready) {
        for(unsigned i=0;i<256;i++) {
            unsigned code=MASK_UNKNOWN;
            if(i&128)code=(i&127)==64 ? MASK_LIT:MASK_SHADED;
            receiver_palette[i]=code<<3; /* red in RGB888 truncates to code in R5 */
        }
        sceKernelDcacheWritebackRange(receiver_palette,sizeof receiver_palette);
        sceKernelDcacheWritebackInvalidateRange(receiver_mask,sizeof receiver_mask);
        palette_ready=1;
    }
    unsigned offset=gfx_draw_buffer_offset();
    unsigned char *vram=sceGeEdramGetAddr();
    /* The 32 unused 8888 pixels at the right of each framebuffer row fit
       64 RGB565 pixels. Render one narrow tile there, then copy it out.
       None of the 480 displayed columns or the live depth buffer is touched. */
    unsigned scratch=offset+480*4;
    receiver_texture_state();sceGuDisable(GU_STENCIL_TEST);sceGuPixelMask(0);
    sceGuTexSync();sceGuDrawBufferList(GU_PSM_5650,(void *)(uintptr_t)scratch,2*GFX_BUFFER_WIDTH);
    sceGuScissor(0,0,MASK_TILE,MASK_HEIGHT);
    sceGuTexMode(GU_PSM_T32,0,0,0);sceGuClutMode(GU_PSM_8888,24,255,0);sceGuClutLoad(32,receiver_palette);
    sceGuTexImage(0,512,512,GFX_BUFFER_WIDTH,vram+offset);sceGuTexFlush();
    for(unsigned x=0;x<MASK_WIDTH;x+=MASK_TILE) {
        ReceiverBlit *v=sceGuGetMemory(2*sizeof *v);
        receiver_sprite(v,2*x,0,2*(x+MASK_TILE),272,0,0,MASK_TILE,MASK_HEIGHT);
        ge_submit_aux(GU_SPRITES,GU_TEXTURE_16BIT|GU_VERTEX_16BIT|GU_TRANSFORM_2D,2,NULL,v);
        work.draws++;
        sceGuCopyImage(GU_PSM_5650,0,0,MASK_TILE,MASK_HEIGHT,2*GFX_BUFFER_WIDTH,vram+scratch,x,0,MASK_STRIDE,receiver_mask);
        sceGuTexSync();
    }
    sceGuDrawBufferList(GU_PSM_8888,(void *)(uintptr_t)offset,GFX_BUFFER_WIDTH);
    sceGuScissor(0,0,480,272);sceGuClutMode(GU_PSM_8888,0,255,0);
    sceGuTexFunc(GU_TFX_MODULATE,GU_TCC_RGBA);sceGuTexWrap(GU_REPEAT,GU_REPEAT);sceGuDisable(GU_TEXTURE_2D);
    restore();
    mask_needs_extension=1;
}
static void apply_receiver_mask(void)
{
#if JGR_VIEW_DIAGNOSTIC
    view_probe_receiver_work(mask_needs_extension ? VIEW_RECEIVER_EXTEND : VIEW_RECEIVER_HOLD);
#endif
    if(mask_needs_extension) {
        /* gfx_prepare_frame has fenced the capture. Extend it once, then
           return all cache lines to the GE for sampling and the next DMA. */
        sceKernelDcacheInvalidateRange(receiver_mask,sizeof receiver_mask);
        extend_receiver_lighting(receiver_mask);
        sceKernelDcacheWritebackInvalidateRange(receiver_mask,sizeof receiver_mask);
        mask_needs_extension=0;
    }
    receiver_texture_state();
    /* Mark only pixels which are both shaded in the mask and opaque actor
       pixels this frame. The ordinary resolve also handles material alpha. */
    sceGuEnable(GU_STENCIL_TEST);sceGuStencilFunc(GU_EQUAL,192,255);sceGuStencilOp(GU_KEEP,GU_KEEP,GU_DECR);
    sceGuPixelMask(0x00ffffff);
    sceGuEnable(GU_COLOR_TEST);sceGuColorFunc(GU_EQUAL,8,8);
    sceGuTexMode(GU_PSM_5650,0,0,0);sceGuTexImage(0,MASK_STRIDE,256,MASK_STRIDE,receiver_mask);
    sceGuTexSync();sceGuTexFlush();
    ReceiverBlit *v=sceGuGetMemory(30*sizeof *v);
    for(unsigned i=0;i<15;i++)receiver_sprite(v+i*2,i*16,0,(i+1)*16,MASK_HEIGHT,i*32,0,32,272);
    ge_submit_aux(GU_SPRITES,GU_TEXTURE_16BIT|GU_VERTEX_16BIT|GU_TRANSFORM_2D,30,NULL,v);work.draws++;
    sceGuDisable(GU_COLOR_TEST);sceGuDisable(GU_TEXTURE_2D);
    sceGuTexFunc(GU_TFX_MODULATE,GU_TCC_RGBA);sceGuTexWrap(GU_REPEAT,GU_REPEAT);
    resolve(64,127);
}
#endif
