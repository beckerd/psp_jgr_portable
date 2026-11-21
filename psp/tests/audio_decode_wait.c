/* Deterministic scheduling around the actual mailbox and its private ME job.
   Kernel time may advance without running the reader. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define JGR_AUDIO_TEST_PSPKERNEL_H
#define JGR_AUDIO_DECODE_TEST 1
typedef int SceUID;
static unsigned clock_us,waits,signals,creates,deletes;
static int locked,alive,credits,fail_create;
static void (*during_wait)(void);
static unsigned sceKernelCpuSuspendIntr(void){assert(!locked);locked=1;return 0;}
static void sceKernelCpuResumeIntr(unsigned key){assert(!key && locked);locked=0;}
static unsigned sceKernelGetSystemTimeLow(void){return clock_us;}
static int sceKernelCreateSema(const char *name,int attr,int count,int maximum,void *opt)
{
    assert(name && !attr && !count && maximum==1 && !opt && !alive);
    if(fail_create)return -1;
    alive=1;credits=0;creates++;return 3;
}
static int sceKernelDeleteSema(int id){assert(id==3 && alive && !locked);alive=0;deletes++;return 0;}
static int sceKernelSignalSema(int id,int count)
{assert(id==3 && alive && count==1 && !locked);credits=1;signals++;return 0;}
static int sceKernelWaitSema(int id,int count,unsigned *remaining)
{
    assert(id==3 && count==1 && !locked && remaining && *remaining<=46000);
    waits++;
    if(credits){credits=0;return 0;}
    if(during_wait){void (*callback)(void)=during_wait;during_wait=NULL;callback();}
    if(!alive)return -1;
    if(credits){credits=0;return 0;}
    clock_us+=*remaining;*remaining=0;return -1;
}
#include "../src/audio_decode.c"

static StreamDecodeJob job,older,reference;
static short pcm[STREAM_DECODE_BLOCKS*32*2];
static int history[2][2];
static void prepare(void)
{
    audio_decode_take(&job);assert(job.blocks);
    assert(!memcmp(job.input,reference.input,job.blocks*18*job.channels));
    assert(!memcmp(job.history,reference.history,sizeof job.history));
    stream_decode_execute(&job);
}
static void finish(void){prepare();audio_decode_retire(&job);}
static void cancel_taken(void){prepare();older=job;audio_decode_enable(0);audio_decode_enable(1);}
static void timeout_taken(void){prepare();older=job;}
static void reject_late(void)
{
    audio_decode_take(&job);assert(job.blocks && job.serial!=older.serial);
    audio_decode_retire(&older);assert(state==TAKEN && !credits);
    stream_decode_execute(&job);audio_decode_retire(&job);
}
static void retire_before_cancel(void){finish();audio_decode_enable(0);}
static void exit_wait(void){prepare();older=job;audio_decode_shutdown();}
static int run(void (*action)(void),unsigned blocks,int channels)
{
    reference.blocks=blocks;reference.channels=channels;
    reference.coefficient1=4040;reference.coefficient2=-1692;
    memcpy(reference.history,history,sizeof history);
    during_wait=action;
    return audio_decode_request(reference.input,blocks,channels,4040,-1692,history,pcm);
}
static void matched(void)
{
    stream_decode_execute(&reference);
    assert(!memcmp(pcm,reference.pcm,reference.blocks*32*2*sizeof(short)));
    assert(!memcmp(history,reference.history,sizeof history));
}
int main(void)
{
    for(unsigned i=0;i<sizeof reference.input;i++)reference.input[i]=(i*137u+41u)%256u;
    for(unsigned i=0;i<sizeof reference.input;i+=18){reference.input[i]=0;reference.input[i+1]=37;}
    fail_create=1;audio_decode_init();audio_decode_enable(1);assert(!run(NULL,1,1));
    fail_create=0;audio_decode_init();audio_decode_init();audio_decode_enable(1);assert(creates==1);
    for(unsigned blocks=1;blocks<=64;blocks++)for(int channels=1;channels<=2;channels++) {
        assert(run(finish,blocks,channels));matched();
    }
    assert(waits==128 && signals==128);
    int original[2][2];memcpy(original,history,sizeof history);memset(pcm,0xa5,sizeof pcm);
    assert(!run(timeout_taken,64,2) && clock_us==46000);
    audio_decode_retire(&older);assert(!memcmp(history,original,sizeof history) && pcm[0]==(short)0xa5a5);
    assert(!run(cancel_taken,64,2) && clock_us==46000);
    assert(!memcmp(history,original,sizeof history) && pcm[0]==(short)0xa5a5);
    /* A leftover signal may wake once before the matching result arrives. */
    credits=1;unsigned before=waits;
    assert(run(reject_late,31,1) && waits-before==2);matched();
    assert(run(retire_before_cancel,64,2));matched();
    assert(!run(NULL,8,2));audio_decode_enable(1);
    assert(!run(exit_wait,64,2));audio_decode_retire(&older);
    audio_decode_shutdown();assert(!alive && deletes==1);
    audio_decode_init();audio_decode_enable(1);assert(run(finish,2,2));matched();
    audio_decode_shutdown();assert(deletes==2);
    unsigned profile[3];audio_decode_profile(profile);assert(profile[0]==131 && profile[2]==3);
    puts("ADX waits, PCM/history, timeout, cancel, stale reply, suspend and shutdown passed");
}
