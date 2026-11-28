#include <stdint.h>
#include <string.h>
#include <pspkernel.h>
#include <pspgu.h>
#include <pspgum.h>
#include "sky_me.h"
#include "citysky.h"
#include "sky_render_job.h"
#include "ge_submit.h"
#include "gfx.h"
#ifdef __PSP__
#include "me_queue.h"
#endif
static SkyMeJob job;
static JgsVert output[2][SKY_ME_OUTPUT_VERTICES] __attribute__((aligned(64)));
static Chars *owner;
static unsigned ticket,front,back,requested;
#ifdef __PSP__
static unsigned job_clean,output_clean[2];
#endif
static SkyMeProfile profile;
typedef char SkyBudget[(sizeof job+sizeof output+sizeof profile+128<=SKY_ME_WORK_BYTES)?1:-1];
void sky_me_profile(SkyMeProfile *out){*out=profile;}
#ifdef __PSP__
static int sky_chunk(int arg){(void)arg;return sky_render_step(&job);}
#endif
/* No output is read until the worker has published all of it. A cancelled
   or obsolete job never becomes a sky for a different camera. */
static int poll(void)
{
    if(!ticket)return 0;
#ifdef __PSP__
    int result=me_idle_poll(ticket);if(result<0)return -1;
    sceKernelDcacheInvalidateRange(&job,SKY_ME_HEADER_BYTES);
#else
    int result=1;
#endif
    ticket=0;if(!result)profile.cancelled++;
    if(result && job.failed)profile.overflow++;
    return result && !job.failed;
}
static void cancel(void)
{
#ifdef __PSP__
    if(ticket)me_idle_cancel(ticket);
#endif
}
void sky_me_begin(Chars *c,const int models[3],const float roots[3][16],unsigned count,const float planes[6][4])
{
    requested=0;
    if(poll()<0){cancel();profile.busy++;return;}
    if(!sky_render_supported(c,models,count)){profile.unavailable++;return;}
    owner=c;back=front^1u;
    job.bank=*c;job.count=count;job.output=output[back];
    memcpy(job.models,models,count*sizeof *models);memcpy(job.roots,roots,count*sizeof *roots);
    memcpy(job.planes,planes,sizeof job.planes);
    job.model=job.phase=job.nvertices=job.ndraws=job.failed=0;
#ifdef __PSP__
    /* Flush loader/BSS dirt once. Thereafter the CPU touches only the header;
       scratch stays ME-owned and output buffers pass directly from ME to GE.
       Back cannot be referenced by the preceding GE list. */
    sceKernelDcacheWritebackInvalidateRange(&job,job_clean ? SKY_ME_HEADER_BYTES:sizeof job);
    job_clean=1;
    if(!output_clean[back]) {
        sceKernelDcacheWritebackInvalidateRange(output[back],sizeof output[back]);
        output_clean[back]=1;
    }
    /* chars_load publishes every immutable storage alias, including split
       motion/geometry pages. Sky animation changes only the copied roots;
       bank replacement is fenced by sky_me_forget. The ranges above are
       the only CPU-written job/output lines, so no whole-cache sweep. */
    ticket=me_idle_begin_published(sky_chunk,0);
#else
    while(!sky_render_step(&job)){};ticket=1;
#endif
    if(ticket){requested=1;profile.submitted++;}else profile.unavailable++;
}
int sky_me_draw(Chars *c,const int models[3],const float roots[3][16],unsigned count,const float planes[6][4])
{
    if(!requested || owner!=c){profile.cpu_draws++;return 0;}
    requested=0;
    int result=poll();
    if(result<0){cancel();profile.late++;profile.cpu_draws++;return 0;}
    if(!result || count!=job.count || memcmp(models,job.models,count*sizeof *models) ||
       memcmp(roots,job.roots,count*sizeof *roots) || memcmp(planes,job.planes,sizeof job.planes)) {
        profile.cpu_draws++;return 0;
    }
    front=back;profile.drawn++;
    const float identity[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};ge_submit_model(identity);
    if(citysky_depth_masked())sceGuEnable(GU_DEPTH_TEST);else sceGuDisable(GU_DEPTH_TEST);
    sceGuDepthMask(GU_TRUE);sceGuDisable(GU_ALPHA_TEST);
    int texture=-1;
    static const int factors[8]={GU_FIX,GU_FIX,GU_OTHER_COLOR,GU_ONE_MINUS_OTHER_COLOR,
        GU_SRC_ALPHA,GU_ONE_MINUS_SRC_ALPHA,GU_DST_ALPHA,GU_ONE_MINUS_DST_ALPHA};
    for(unsigned i=0;i<job.ndraws;i++) {
        const SkyMeDraw *d=job.draws+i;
        if(d->flags&1) {
            unsigned src=d->flags&16 ? (d->flags>>5)&7:4,dst=d->flags&16 ? (d->flags>>8)&7:5;
            sceGuEnable(GU_BLEND);sceGuBlendFunc(GU_ADD,factors[src],factors[dst],src==1?0xffffff:0,dst==1?0xffffff:0);
        } else sceGuDisable(GU_BLEND);
        if(d->flags&4){sceGuDisable(GU_TEXTURE_2D);texture=-1;}
        else {sceGuEnable(GU_TEXTURE_2D);if(texture!=(int)d->texture){chars_bind_material_texture(c,d->texture);texture=d->texture;}}
        if(d->flags&2)sceGuDisable(GU_CULL_FACE);else {sceGuEnable(GU_CULL_FACE);sceGuFrontFace(GU_CCW);}
        ge_submit_draw(GU_TRIANGLES,GU_TEXTURE_32BITF|GU_COLOR_8888|GU_VERTEX_32BITF|GU_TRANSFORM_3D,
            d->count,NULL,output[front]+d->first);c->drawn_tris+=d->count/3;
    }
    sceGuEnable(GU_DEPTH_TEST);sceGuDepthMask(GU_FALSE);sceGuDisable(GU_BLEND);
    sceGuEnable(GU_CULL_FACE);sceGuFrontFace(GU_CW);sceGuDisable(GU_TEXTURE_2D);
    sceGumMatrixMode(GU_MODEL);sceGumLoadIdentity();return 1;
}
void sky_me_forget(Chars *c)
{
    if(owner!=c)return;
    /* Loading/teardown may fence borrowed assets. Gameplay only polls. */
    gfx_wait_idle();
#ifdef __PSP__
    if(ticket) {while(me_idle_wait(ticket)<0)sceKernelDelayThread(1000);
        sceKernelDcacheInvalidateRange(&job,SKY_ME_HEADER_BYTES);ticket=0;}
#else
    ticket=0;
#endif
    owner=NULL;requested=0;
}
