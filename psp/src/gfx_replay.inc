/* Replay the SAME completed list before chars_frame_end or arena reuse.
   Only two reserved NOPs may be patched, with the GE idle. Prefixes execute
   from the original GE context, preserving all earlier draws/depth/order.
   No per-draw clocks, callbacks, waits or disk writes in the normal frame. */
#if JGR_GPU_REPLAY
#include <stdlib.h>
#include <string.h>
#include "ge_list.h"
typedef struct {
    unsigned offset,scope,type,format,count;
    uintptr_t indices,vertices;
    unsigned material;uintptr_t bank;unsigned batch,texture,flags;
} ReplayDraw;
typedef struct {
    unsigned offset,scope,draws,count;
    unsigned us[GPU_REPLAY_ROUNDS*GPU_REPLAY_SAMPLES];
    unsigned prime_us[GPU_REPLAY_ROUNDS*GPU_REPLAY_SAMPLES];
} ReplayPoint;
static struct {
    unsigned armed,recording,ready,error,points,draws,scope,chunk_draws,bytes;
    unsigned material;uintptr_t bank;unsigned batch,texture,flags;
    unsigned image_checks,image_mismatches,original_hash,final_hash,commands_before,commands_after;
    unsigned normal_sync_us,normal_finish_us,normal_begin_us,normal_tail_us,normal_fence_us;
    unsigned normal_valid,normal_serial,normal_submit_us,normal_overlap_us;
    ReplayPoint point[GPU_REPLAY_POINTS];ReplayDraw draw[GPU_REPLAY_DRAWS];
    PspGeContext initial __attribute__((aligned(64))),final __attribute__((aligned(64)));
} replay;
#ifdef __PSP__
typedef char ReplayBackendBudget[(sizeof replay+128<=72u*1024u)?1:-1];
#endif
static int (*replay_cancelled)(void);
void gfx_replay_cancel_hook(int (*cancelled)(void)){replay_cancelled=cancelled;}
void gfx_replay_arm(void){memset(&replay,0,sizeof replay);replay.armed=1;}
int gfx_replay_busy(void){return replay.armed || replay.recording;}
int gfx_replay_ready(void){return replay.ready;}
unsigned gfx_replay_result(void){return replay.error;}
void gfx_replay_ack(void){replay.ready=0;}
static void replay_error(unsigned error){if(!replay.error)replay.error=error;}
static unsigned replay_hash(const void *data,unsigned size)
{
    const unsigned char *p=data;unsigned h=2166136261u;
    for(unsigned i=0;i<size;i++)h=(h^p[i])*16777619u;
    return h;
}
static void replay_mark(int force)
{
    if(!replay.recording || replay.error)return;
    if(!force && replay.points && replay.point[replay.points-1].draws==replay.draws)return;
    if(replay.points==GPU_REPLAY_POINTS || (unsigned)sceGuCheckList()+16u>list_capacity) {
        replay_error(REPLAY_OVERFLOW);return;
    }
    ReplayPoint *p=replay.point+replay.points++;
    p->offset=(unsigned)sceGuCheckList();p->scope=replay.scope;p->draws=replay.draws;
    /* GE NOP=0. Write through the same alias as the live SDK list. */
    gu_list->current[0]=gu_list->current[1]=0;gu_list->current+=2;
    replay.chunk_draws=0;
}
void gfx_replay_scope(unsigned section,unsigned group)
{
    if(!replay.recording)return;
    unsigned scope=section|(group<<8);
    if(scope!=replay.scope) {
        replay_mark(0);replay.scope=scope;replay.chunk_draws=0;
        replay.material=0;replay.bank=0;replay.batch=replay.texture=replay.flags=0;
    }
}
void gfx_replay_material(unsigned kind,const void *bank,unsigned batch,unsigned texture,unsigned flags)
{
    if(!replay.recording)return;
    replay.material=kind;replay.bank=(uintptr_t)bank;replay.batch=batch;replay.texture=texture;replay.flags=flags;
}
void gfx_replay_draw(unsigned kind,unsigned primitive,unsigned format,unsigned count,
                     const void *indices,const void *vertices)
{
    if(!replay.recording || replay.error)return;
    if(replay.draws==GPU_REPLAY_DRAWS){replay_error(REPLAY_OVERFLOW);return;}
    if(replay.chunk_draws==64)replay_mark(0);
    if(replay.error)return;
    replay.draw[replay.draws++]=(ReplayDraw){(unsigned)sceGuCheckList(),replay.scope,(kind<<24)|primitive,
        format,count,(uintptr_t)indices,(uintptr_t)vertices,replay.material,replay.bank,replay.batch,replay.texture,replay.flags};
    replay.chunk_draws++;
}
static void replay_begin_context(void)
{
    if(!replay.armed)return;
    if(sceGeSaveContext(&replay.initial)<0)replay_error(REPLAY_CONTEXT);
}
static void replay_begin_list(void)
{
    if(!replay.armed)return;
    replay.armed=0;replay.recording=1;replay.scope=GFX_OTHER;replay_mark(1);
}
static void replay_finish_list(void)
{
    if(replay.recording)replay_mark(1);
}
static void replay_submitted(unsigned bytes)
{
    if(replay.recording)replay.bytes=bytes;
}
static void replay_patch(const ReplayPoint *p,int stop)
{
    unsigned *words=(void *)((unsigned char *)dlist+p->offset);
    words[0]=stop ? 0x0f000000u:0;words[1]=stop ? 0x0c000000u:0;
    uintptr_t start=(uintptr_t)words&~(uintptr_t)63u;
    sceKernelDcacheWritebackRange((void *)start,128);
}
static int replay_execute(unsigned *elapsed)
{
    hang_mark(HANG_GE_WAIT); /* heartbeat outside the measured interval */
    if(sceGeRestoreContext(&replay.initial)<0){replay_error(REPLAY_CONTEXT);return 0;}
    unsigned start=sceKernelGetSystemTimeLow();
    int id=sceGeListEnQueue(dlist,NULL,-1,NULL);
    if(id<0){replay_error(REPLAY_QUEUE);return 0;}
    int result=sceGeListSync(id,0);
    *elapsed=sceKernelGetSystemTimeLow()-start;
    if(result!=0) {
        replay_error(REPLAY_SYNC);sceGeListDeQueue(id);
        /* A failed list wait is NOT permission to patch memory the GE may
           still read. Fence the queue before cleanup. A broken driver stays
           here for the existing watchdog instead of reusing live storage. */
        while(sceGeDrawSync(0)!=0)sceKernelDelayThread(1000);
        return 0;
    }
    return 1;
}
static unsigned char *replay_colour(void)
{
#ifdef JGR_REPLAY_TEST_COLOUR
    return JGR_REPLAY_TEST_COLOUR;
#else
    return (void *)(((uintptr_t)sceGeEdramGetAddr()|0x40000000u)+(uintptr_t)draw_buffer);
#endif
}
/* The game's heap may be fragmented even when total free space is ample.
   Seventeen small blocks avoid needing one contiguous 255 KiB allocation. */
#define REPLAY_IMAGE_ROWS 16u
#define REPLAY_IMAGE_BLOCKS ((SCR_H+REPLAY_IMAGE_ROWS-1)/REPLAY_IMAGE_ROWS)
typedef struct {unsigned char *block[REPLAY_IMAGE_BLOCKS];} ReplayImage;
static unsigned char *replay_image_row(const ReplayImage *reference,unsigned y)
{return reference->block[y/REPLAY_IMAGE_ROWS]+(y%REPLAY_IMAGE_ROWS)*SCR_W*GFX_COLOR_BYTES;}
static void replay_copy_image(const ReplayImage *reference,int restore)
{
    unsigned char *pixels=replay_colour();
    for(unsigned y=0;y<SCR_H;y++) {
        unsigned char *p=pixels+y*BUF_WIDTH*GFX_COLOR_BYTES,*r=replay_image_row(reference,y);
        if(restore)memcpy(p,r,SCR_W*GFX_COLOR_BYTES);else memcpy(r,p,SCR_W*GFX_COLOR_BYTES);
    }
}
static int replay_check_image(const ReplayImage *reference)
{
    const unsigned char *pixels=replay_colour();replay.image_checks++;
    for(unsigned y=0;y<SCR_H;y++)if(memcmp(replay_image_row(reference,y),
            pixels+y*BUF_WIDTH*GFX_COLOR_BYTES,SCR_W*GFX_COLOR_BYTES)) {
        replay.image_mismatches++;replay_error(REPLAY_IMAGE);return 0;
    }
    return 1;
}
static int replay_cancel(void)
{if(replay_cancelled && replay_cancelled()){replay_error(REPLAY_CANCEL);return 1;}return 0;}
static void replay_after_fence(const GfxFrameSample *normal,unsigned wait_us)
{
    if(!replay.recording)return;
    replay.recording=0;
    replay.normal_sync_us=wait_us;replay.normal_finish_us=normal->gpu_finish_us;
    replay.normal_begin_us=normal->gpu_list_begin_us;replay.normal_tail_us=normal->gpu_tail_us;
    replay.normal_fence_us=normal->gpu_fence_begin_us;replay.normal_valid=normal->gpu_finish_seen;
    replay.normal_serial=normal->serial;replay.normal_submit_us=normal->submit_us;
    replay.normal_overlap_us=frame_logic_us;
    ReplayImage image={0};const ReplayImage *reference=&image;int final_saved=0;unsigned ignored=0;
    if(replay.error)goto done;
    if(!replay.bytes || replay.bytes>list_capacity){replay_error(REPLAY_OVERFLOW);goto done;}
    if(sceGeSaveContext(&replay.final)<0){replay_error(REPLAY_CONTEXT);goto done;}
    final_saved=1;
    for(unsigned i=0;i<REPLAY_IMAGE_BLOCKS;i++) {
        image.block[i]=malloc(REPLAY_IMAGE_ROWS*SCR_W*GFX_COLOR_BYTES);
        if(!image.block[i]){replay_error(REPLAY_ALLOC);goto done;}
    }
    replay_copy_image(reference,0);replay.original_hash=2166136261u;
    for(unsigned y=0;y<SCR_H;y++)for(unsigned x=0;x<SCR_W*GFX_COLOR_BYTES;x++)
        replay.original_hash=(replay.original_hash^replay_image_row(reference,y)[x])*16777619u;
    replay.commands_before=replay_hash(dlist,replay.bytes);
    /* The original list is complete and resident. No game simulation,
       frame teardown, new pose/skin jobs or asset mutation happens here.
       Existing audio/background workers remain enabled. */
    if(!replay_execute(&ignored) || !replay_check_image(reference))goto restore;
    for(unsigned round=0;round<GPU_REPLAY_ROUNDS && !replay.error;round++) {
        for(unsigned at=0;at<replay.points && !replay.error;at++) {
            unsigned index=round ? replay.points-1-at:at;
            ReplayPoint *p=replay.point+index;
            for(unsigned sample=0;sample<=GPU_REPLAY_SAMPLES && !replay.error;sample++) {
                if(replay_cancel())break;
                unsigned prime=0,us=0;
                /* A full frame primes every prefix trial consistently. Image
                   verification is outside both measured execution intervals. */
                if(!replay_execute(&prime) || !replay_check_image(reference))break;
                replay_patch(p,1);
                int ok=replay_execute(&us);
                replay_patch(p,0); /* restore even after queue/sync failure */
                if(!ok)break;
                if(sample) {
                    unsigned slot=round*GPU_REPLAY_SAMPLES+sample-1;
                    p->us[slot]=us;p->prime_us[slot]=prime;p->count++;
                }
            }
        }
    }
restore:
    replay.commands_after=replay_hash(dlist,replay.bytes);
    if(replay.commands_after!=replay.commands_before)replay_error(REPLAY_COMMANDS);
    /* Always leave a full normal frame and the SDK's expected GE end state.
       A cancelled/invalid benchmark restores the original colour bytes. */
    if(!replay_execute(&ignored) || !replay_check_image(reference))replay_copy_image(reference,1);
    if(!replay.error)replay.final_hash=replay.original_hash;
done:
    if(final_saved && sceGeRestoreContext(&replay.final)<0)replay_error(REPLAY_CONTEXT);
    for(unsigned i=0;i<REPLAY_IMAGE_BLOCKS;i++)free(image.block[i]);
    replay.ready=1;
}
void gfx_replay_dump(FILE *out)
{
    fprintf(out,"REPLAY error=%u points=%u draws=%u bytes=%u capacity=%u checks=%u mismatches=%u original_hash=%08x final_hash=%08x commands_before=%08x commands_after=%08x colour_copy_bytes=%u\n",
        replay.error,replay.points,replay.draws,replay.bytes,list_capacity,replay.image_checks,replay.image_mismatches,
        replay.original_hash,replay.final_hash,replay.commands_before,replay.commands_after,SCR_W*SCR_H*GFX_COLOR_BYTES);
    fprintf(out,"ORIGINAL serial=%u gpu_valid=%u begin_us=%u tail_us=%u finish_us=%u fence_us=%u sync_us=%u submit_us=%u overlap_logic_us=%u\n",
        replay.normal_serial,replay.normal_valid,replay.normal_begin_us,replay.normal_tail_us,replay.normal_finish_us,
        replay.normal_fence_us,replay.normal_sync_us,replay.normal_submit_us,replay.normal_overlap_us);
    for(unsigned i=0;i<replay.points;i++) {
        const ReplayPoint *p=replay.point+i;
        fprintf(out,"PREFIX index=%u offset=%u section=%u group=%u draws=%u samples=%u\n",i,p->offset,p->scope&255,p->scope>>8,p->draws,p->count);
        for(unsigned j=0;j<p->count;j++)fprintf(out,"EXECUTION prefix=%u round=%u sample=%u us=%u full_us=%u\n",i,j/GPU_REPLAY_SAMPLES,j%GPU_REPLAY_SAMPLES,p->us[j],p->prime_us[j]);
    }
    for(unsigned i=0;i<replay.draws;i++) {
        const ReplayDraw *d=replay.draw+i;
        fprintf(out,"DRAW index=%u offset=%u section=%u group=%u kind=%u primitive=%u format=%08x count=%u indices=%08x vertices=%08x material=%u bank=%08x batch=%u texture=%u flags=%08x\n",
            i,d->offset,d->scope&255,d->scope>>8,d->type>>24,d->type&0xffffff,d->format,d->count,
            (unsigned)d->indices,(unsigned)d->vertices,d->material,(unsigned)d->bank,d->batch,d->texture,d->flags);
    }
}
#else
#define replay_begin_context() ((void)0)
#define replay_begin_list() ((void)0)
#define replay_finish_list() ((void)0)
#define replay_submitted(bytes) ((void)0)
#endif
