/* CPU-side GE finish callback. No printf, allocation, waits, ME calls or
   per-draw interrupts. A finish observation includes callback dispatch delay;
   list lifetime also includes GE stalls while the CPU builds the list. */
#include "render_isolation.h"
#if JGR_RENDER_ISOLATION || JGR_GPU_REPLAY
static unsigned probe_enabled,probe_mask,probe_category,probe_restore,probe_serial;
static unsigned probe_begin_us,probe_tail_us,probe_token;
static unsigned probe_tag;
static volatile unsigned probe_expected,probe_finished,probe_finish_us;
#if JGR_GPU_FOCUS
static GpuFocusWork gpu_focus_work;
static unsigned gpu_focus_group,gpu_focus_calls,gpu_focus_bytes;
static void gpu_focus_close(void)
{
    if(!gpu_focus_group)return;
    unsigned g=gpu_focus_group-1;
    gpu_focus_work.calls[g]+=ge_submit_count()-gpu_focus_calls;
    gpu_focus_work.bytes[g]+=(unsigned)sceGuCheckList()-gpu_focus_bytes;
    gpu_focus_group=0;
}
#endif
static void probe_finish_callback(int id)
{
    unsigned token=(unsigned)id;
    if(!token || token!=probe_expected)return;
    unsigned now=sceKernelGetSystemTimeLow();
    probe_finish_us=now;__sync_synchronize();probe_finished=token;
}
void gfx_raster_probe(int enabled,unsigned mask)
{probe_enabled=!!enabled;probe_mask=mask&(JGR_GPU_FOCUS ? ISO_GPU_RASTER:ISO_ALL);if(!enabled)probe_tag=0;}
void gfx_raster_tag(unsigned tag){probe_tag=tag;}
void gfx_raster_override(int masked)
{
    if(!probe_enabled)return;
    masked=!!masked;
    if((unsigned)masked==probe_category)return;
    /* An SDK zero-width scissor underflows its inclusive end coordinate.
       A valid 1x1 rectangle removes almost all pixel/texture work safely. */
    sceGuScissor(0,0,masked ? 1:SCR_W,masked ? 1:SCR_H);
    probe_category=masked;probe_restore=1;
}
void gfx_raster_scope(unsigned category)
{gfx_raster_override(!!(probe_mask&category));}
#if JGR_GPU_FOCUS
void gfx_gpu_scope(unsigned group)
{
    if(!probe_enabled)return;
    gpu_focus_close();
    if(group>=GPU_FOCUS_GROUPS)group=0;
    gfx_raster_scope(group ? ISO_EFFECTS|(ISO_PICKUPS<<(group-1)):ISO_EFFECTS);
    if(group) {
        gpu_focus_group=group;gpu_focus_work.visits[group-1]++;
        gpu_focus_calls=ge_submit_count();gpu_focus_bytes=(unsigned)sceGuCheckList();
    }
}
#endif
static void probe_section(int section)
{
#if JGR_GPU_FOCUS
    gpu_focus_close();
#endif
    unsigned category=section==GFX_HUD ? 0:section==GFX_STAGE ? ISO_CITY:
        section==GFX_PROPS ? ISO_PROPS:(section==GFX_EFFECTS || section==GFX_TAGS) ? ISO_EFFECTS:ISO_OTHER;
    gfx_raster_scope(category);
}
static void probe_begin(void)
{
#if JGR_GPU_FOCUS
    gpu_focus_work=(GpuFocusWork){0};gpu_focus_group=0;
#endif
    probe_expected=0;__sync_synchronize();probe_finished=probe_finish_us=0;
    probe_token=probe_enabled ? ((++probe_serial-1)%65535u)+1:0;
    probe_begin_us=probe_enabled ? sceKernelGetSystemTimeLow():0;probe_tail_us=0;
    probe_category=0;
    if(probe_enabled || probe_restore){sceGuScissor(0,0,SCR_W,SCR_H);probe_restore=0;}
    __sync_synchronize();probe_expected=probe_token;
}
static void probe_finish_list(void)
{
#if JGR_GPU_FOCUS
    gpu_focus_close();
#endif
    if(!probe_token){sceGuFinish();return;}
    probe_tail_us=sceKernelGetSystemTimeLow();sceGuFinishId(probe_token);
}
static void probe_submit(GfxFrameSample *s)
{
    s->probe_token=probe_token;s->probe_mask=probe_tag ? probe_tag:probe_mask;
    s->gpu_list_begin_us=probe_begin_us;s->gpu_tail_us=probe_tail_us;
#if JGR_GPU_FOCUS
    s->gpu_focus=gpu_focus_work;
#endif
}
static void probe_complete(GfxFrameSample *s,unsigned fence_begin)
{
    unsigned token=probe_finished;__sync_synchronize();
    s->gpu_fence_begin_us=fence_begin;
    s->gpu_finish_seen=s->probe_token && token==s->probe_token;
    s->gpu_finish_us=s->gpu_finish_seen ? probe_finish_us:0;
}
#else
void gfx_raster_probe(int enabled,unsigned mask){(void)enabled;(void)mask;}
void gfx_raster_scope(unsigned category){(void)category;}
void gfx_raster_override(int masked){(void)masked;}
void gfx_raster_tag(unsigned tag){(void)tag;}
#define probe_section(section) ((void)0)
#define probe_begin() ((void)0)
#define probe_finish_list() sceGuFinish()
#define probe_submit(s) ((void)0)
#define probe_complete(s,t) ((void)0)
#endif
