#include <pspkernel.h>
#include <string.h>
#include "audio_decode.h"
#include "diagnostics.h"

/* The stream reader owns the file and its unpublished ring slot until the
   request returns. Only the callback on the same CPU borrows those pointers.
   The ME receives compressed bytes and returns PCM in its own transaction. */
static struct {
    const unsigned char *input;
    short *output;
    unsigned serial,blocks;
    int channels,coefficient1,coefficient2,history[2][2];
} request;
enum { IDLE,QUEUED,TAKEN,DONE };
static int state,enabled;
static SceUID completion=-1;
#if JGR_RUNTIME_REPORTS
static unsigned completed,cancelled,blocks_completed;
#endif

void audio_decode_init(void)
{
    if(completion<0)completion=sceKernelCreateSema("adx_decode_done",0,0,1,NULL);
}

void audio_decode_enable(int on)
{
    unsigned key=sceKernelCpuSuspendIntr();
    enabled=on && completion>=0;
    SceUID wake=-1;
    if(!enabled && (state==QUEUED || state==TAKEN)) {
        state=IDLE;wake=completion;
    }
    sceKernelCpuResumeIntr(key);
    if(wake>=0)sceKernelSignalSema(wake,1);
}

void audio_decode_shutdown(void)
{
    /* Deleting the semaphore also releases a reader still inside its wait.
       A transaction that already published PCM can still commit its history. */
    unsigned key=sceKernelCpuSuspendIntr();
    SceUID wake=completion;completion=-1;enabled=0;
    if(state!=DONE)state=IDLE;
    sceKernelCpuResumeIntr(key);
    if(wake>=0)sceKernelDeleteSema(wake);
}

int audio_decode_request(const unsigned char *p,unsigned blocks,int channels,int c1,int c2,int hist[2][2],short *out)
{
    if(!blocks || blocks>STREAM_DECODE_BLOCKS || (channels!=1 && channels!=2))return 0;
    unsigned key=sceKernelCpuSuspendIntr();
    if(!enabled || state!=IDLE){sceKernelCpuResumeIntr(key);return 0;}
    unsigned serial=++request.serial;
    request.input=p;request.output=out;request.blocks=blocks;request.channels=channels;
    request.coefficient1=c1;request.coefficient2=c2;memcpy(request.history,hist,sizeof request.history);
    SceUID wake=completion;state=QUEUED;
    sceKernelCpuResumeIntr(key);

    unsigned started=sceKernelGetSystemTimeLow();
    int result=0;
    for(;;) {
        unsigned elapsed=sceKernelGetSystemTimeLow()-started;
        unsigned remaining=elapsed<46000u ? 46000u-elapsed:0;
        int waited=remaining ? sceKernelWaitSema(wake,1,&remaining):-1;
        key=sceKernelCpuSuspendIntr();
        if(request.serial!=serial || state==DONE || state==IDLE || waited<0)break;
        /* A signal left at the timeout/cancellation boundary belongs to an
           older request. The current serial and original deadline still apply. */
        sceKernelCpuResumeIntr(key);
    }
    if(request.serial==serial) {
        if(state==DONE) {
            memcpy(hist,request.history,sizeof request.history);
            result=1;
#if JGR_RUNTIME_REPORTS
            completed++;blocks_completed+=blocks;
#endif
        }
        state=IDLE;request.input=NULL;request.output=NULL;
    }
#if JGR_RUNTIME_REPORTS
    if(!result)cancelled++;
#endif
    sceKernelCpuResumeIntr(key);
    return result;
}

void audio_decode_take(StreamDecodeJob *job)
{
    unsigned key=sceKernelCpuSuspendIntr();job->blocks=0;
    if(enabled && state==QUEUED) {
        job->serial=request.serial;job->blocks=request.blocks;job->channels=request.channels;
        job->coefficient1=request.coefficient1;job->coefficient2=request.coefficient2;
        memcpy(job->history,request.history,sizeof job->history);
        memcpy(job->input,request.input,request.blocks*18u*request.channels);
        state=TAKEN;
    }
    sceKernelCpuResumeIntr(key);
}

void audio_decode_retire(const StreamDecodeJob *job)
{
    unsigned key=sceKernelCpuSuspendIntr();
    SceUID wake=-1;
    if(enabled && state==TAKEN && job->serial==request.serial && job->blocks==request.blocks) {
        memcpy(request.output,job->pcm,request.blocks*32u*2u*sizeof(short));
        memcpy(request.history,job->history,sizeof request.history);
        state=DONE;wake=completion;
    }
    sceKernelCpuResumeIntr(key);
    if(wake>=0)sceKernelSignalSema(wake,1);
}

#if JGR_RUNTIME_REPORTS
void audio_decode_profile(unsigned out[3])
{
    unsigned key=sceKernelCpuSuspendIntr();out[0]=completed;out[1]=blocks_completed;out[2]=cancelled;
    completed=blocks_completed=cancelled=0;sceKernelCpuResumeIntr(key);
}
#endif
