#include "pedestrian_me.h"
#include "fps_profile.h"
#include <stdint.h>
#ifdef __PSP__
#include <pspkernel.h>
#include "me.h"
#include "me_queue.h"
#endif
static int enabled=1;
static PedestrianMeProfile profile;
int pedestrian_me_enabled(void){return enabled;}
void pedestrian_me_mode(int on){enabled=!!on;}
void pedestrian_me_profile(PedestrianMeProfile *out){*out=profile;profile=(PedestrianMeProfile){0};}
void pedestrian_me_account(unsigned chunks,unsigned ticks,unsigned maximum,unsigned wait_us)
{
    profile.batches++;profile.chunks+=chunks;profile.ticks+=ticks;profile.wait_us+=wait_us;
    if(maximum>profile.max_ticks)profile.max_ticks=maximum;
}
#ifdef __PSP__
static struct {int (*step)(void *);void *job;} __attribute__((aligned(64))) dispatch[2];
static struct {void *job;size_t bytes;unsigned ticket;} pending[2];
typedef char PedTransportBudget[(sizeof dispatch+sizeof profile+64<=256)?1:-1];
static int pedestrian_worker(int arg)
{return dispatch[arg].step(dispatch[arg].job);}
static int pedestrian_submit(unsigned slot,int (*step)(void *),void *job,size_t bytes)
{
    if(enabled && me_available()) {
        dispatch[slot].step=step;dispatch[slot].job=job;
        sceKernelDcacheWritebackInvalidateRange(job,bytes);
        unsigned ticket=me_queue_begin(pedestrian_worker,(int)slot);
        if(ticket) {pending[slot].job=job;pending[slot].bytes=bytes;pending[slot].ticket=ticket;return 1;}
    }
    profile.fallbacks++;return 0;
}
#endif
int pedestrian_me_begin(int (*step)(void *),void *job,size_t bytes)
{
#ifdef __PSP__
    if(pending[0].job)return 0;
    return pedestrian_submit(0,step,job,bytes);
#else
    (void)step;(void)job;(void)bytes;
    profile.fallbacks++;return 0;
#endif
}
int pedestrian_me_chain(int (*step)(void *),void *job,size_t bytes)
{
#ifdef __PSP__
    if(!pending[0].job || pending[1].job)return 0;
    /* Only the new descriptor receives range writeback/invalidation. Its
       predecessor's result lines still belong to the ME; the CPU has not
       dirtied them, so queue submission's global writeback cannot clobber it. */
    return pedestrian_submit(1,step,job,bytes);
#else
    (void)step;(void)job;(void)bytes;return 0;
#endif
}
int pedestrian_me_finish(void)
{
#ifdef __PSP__
    if(pending[0].job) {
        int complete=1;
        for(unsigned i=0;i<2;i++)if(pending[i].job) {
            unsigned chunks=0,ticks=0,maximum=0,begin=JGR_WAIT_CLOCK();int result;
            while((result=me_queue_wait(pending[i].ticket,&chunks,&ticks,&maximum))<0)sceKernelDelayThread(1000);
            pedestrian_me_account(chunks,ticks,maximum,JGR_WAIT_CLOCK()-begin);
            if(!result){complete=0;profile.fallbacks++;}
        }
        /* The successor can modify its predecessor's results. Retire both
           tickets before exposing ANY result to CPU commit or replay. */
        for(unsigned i=0;i<2;i++)if(pending[i].job) {
            sceKernelDcacheInvalidateRange(pending[i].job,pending[i].bytes);
            pending[i].job=NULL;pending[i].ticket=0;
        }
        return complete;
    }
#endif
    return 0;
}
int pedestrian_me_execute(int (*step)(void *),void *job,size_t bytes)
{return pedestrian_me_begin(step,job,bytes) && pedestrian_me_finish();}
