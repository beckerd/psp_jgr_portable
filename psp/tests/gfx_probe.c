#include <assert.h>
#include <stdio.h>
#define JGR_RENDER_ISOLATION 1
#define JGR_VIEW_CAPTURE 1
#define JGR_FPS_LOGGING 1
#include "gfx.h"
static unsigned now,scissors,width,height,finished,callback_in_finish;
#if JGR_GPU_FOCUS
static unsigned focus_bytes,focus_calls;
static unsigned sceGuCheckList(void){return focus_bytes;}
static unsigned ge_submit_count(void){return focus_calls;}
#endif
static unsigned sceKernelGetSystemTimeLow(void){return now;}
static void sceGuScissor(int x,int y,int w,int h)
{assert(!x && !y && w>=1 && h>=1);scissors++;width=w;height=h;}
static void sceGuFinish(void){finished=0;}
static void probe_finish_callback(int);
static void sceGuFinishId(unsigned id)
{finished=id;if(callback_in_finish){now+=5;probe_finish_callback(id);}}
#include "../src/gfx_probe.inc"
int main(void)
{
    GfxFrameSample sample={0};probe_begin();probe_finish_list();assert(!finished && !scissors);
    for(unsigned mask=0;mask<=ISO_ALL;mask++) {
        gfx_raster_probe(1,mask);now=100;probe_begin();assert(width==SCR_W && height==SCR_H);
        gfx_raster_scope(ISO_PEDS);assert(width==((mask&ISO_PEDS) ? 1:SCR_W));
        probe_section(GFX_ACTORS);assert(width==((mask&ISO_OTHER) ? 1:SCR_W));
        probe_section(GFX_STAGE);assert(width==((mask&ISO_CITY) ? 1:SCR_W));
        probe_section(GFX_PROPS);assert(width==((mask&ISO_PROPS) ? 1:SCR_W));
        probe_section(GFX_TAGS);assert(width==((mask&ISO_EFFECTS) ? 1:SCR_W));
        probe_section(GFX_HUD);assert(width==SCR_W && height==SCR_H);
        unsigned before=scissors;probe_section(GFX_HUD);assert(scissors==before);
        now=220;callback_in_finish=1;probe_finish_list();probe_submit(&sample);
        assert(sample.gpu_list_begin_us==100 && sample.gpu_tail_us==220 && sample.probe_mask==mask);
        /* Finish can interrupt FinishId before main publishes metadata. */
        probe_complete(&sample,300);assert(sample.gpu_finish_seen && sample.gpu_finish_us==225);
        now=400;probe_finish_callback(finished+1);probe_complete(&sample,410);
        assert(sample.gpu_finish_us==225);
    }
    unsigned stale=finished;gfx_raster_probe(0,0);probe_begin();probe_finish_callback(stale);
    probe_submit(&sample);probe_complete(&sample,500);assert(!sample.gpu_finish_seen);
    gfx_raster_probe(1,ISO_ALL);probe_serial=65534;now=0xfffffff0u;probe_begin();
    callback_in_finish=0;now=0xfffffff8u;probe_finish_list();probe_submit(&sample);
    probe_complete(&sample,1);assert(!sample.gpu_finish_seen); /* missing never invented */
    now=4;probe_finish_callback(finished);probe_complete(&sample,10);
    assert(sample.gpu_finish_seen && sample.gpu_finish_us-sample.gpu_list_begin_us==20u);
    probe_begin();assert(probe_token==1);probe_finish_callback(65535);
    probe_submit(&sample);probe_complete(&sample,20);assert(!sample.gpu_finish_seen);
    gfx_raster_probe(1,0);gfx_raster_tag(72);probe_begin();gfx_raster_override(1);assert(width==1);
    gfx_raster_scope(ISO_CITY);assert(width==SCR_W);probe_submit(&sample);assert(sample.probe_mask==72);
    gfx_raster_probe(0,0);assert(!probe_tag);
#if JGR_GPU_FOCUS
    for(unsigned selected=0;selected<=GPU_FOCUS_COUNT;selected++) {
        unsigned mode=selected ? ISO_PICKUPS<<(selected-1):ISO_CITY_TEXTURE;
        gfx_raster_probe(1,mode);probe_begin();
        for(unsigned g=1;g<GPU_FOCUS_GROUPS;g++) {
            gfx_gpu_scope(g);assert(width==(g==selected ? 1:SCR_W));
            focus_calls+=g;focus_bytes+=g*40;
        }
        probe_section(GFX_HUD);assert(width==SCR_W);
        focus_calls+=10;focus_bytes+=400;
        probe_submit(&sample);
        for(unsigned g=1;g<GPU_FOCUS_GROUPS;g++) {
            assert(sample.gpu_focus.calls[g-1]==g && sample.gpu_focus.bytes[g-1]==g*40);
            assert(sample.gpu_focus.visits[g-1]==1);
        }
        gfx_raster_probe(0,0);probe_begin();gfx_gpu_scope(GPU_FOCUS_ARROWS);
        assert(width==SCR_W);probe_submit(&sample);
        assert(!sample.gpu_focus.calls[4] && !sample.gpu_focus.visits[4]);
    }
    gfx_raster_probe(1,ISO_EFFECTS);probe_begin();
    gfx_gpu_scope(GPU_FOCUS_PICKUPS);assert(width==1);
    gfx_gpu_scope(GPU_FOCUS_NONE);assert(width==1);
    probe_section(GFX_PROPS);assert(width==SCR_W);
#endif
    puts("graphics probe checks passed: scissor/restoration/tokens/callback ordering/wrap");return 0;
}
