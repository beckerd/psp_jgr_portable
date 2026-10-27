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
static struct {void *job;size_t bytes;unsigned ticket;int complete;} pending[2];
typedef char PedTransportBudget[(sizeof dispatch+sizeof profile+64<=256)?1:-1];
static int pedestrian_worker(int arg)
{return dispatch[arg].step(dispatch[arg].job);}
static int pedestrian_submit(unsigned slot,int (*step)(void *),void *job,size_t bytes)
{
    if(enabled && me_available()) {
        dispatch[slot].step=step;dispatch[slot].job=job;
        sceKernelDcacheWritebackInvalidateRange(job,bytes);
        unsigned ticket=me_queue_begin(pedestrian_worker,(int)slot);
        if(ticket) {pending[slot].job=job;pending[slot].bytes=bytes;pending[slot].ticket=ticket;pending[slot].complete=1;return 1;}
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
static int pedestrian_collect(int blocking)
{
#ifdef __PSP__
    if(pending[0].job) {
        int complete=1,owned=0;
        for(unsigned i=0;i<2;i++)if(pending[i].ticket) {
            unsigned chunks=0,ticks=0,maximum=0,begin=JGR_WAIT_CLOCK();int result;
            if(blocking) {
                while((result=me_queue_wait(pending[i].ticket,&chunks,&ticks,&maximum))<0)sceKernelDelayThread(1000);
            } else result=me_queue_poll(pending[i].ticket,&chunks,&ticks,&maximum);
            if(result<0){owned=1;continue;}
            pedestrian_me_account(chunks,ticks,maximum,JGR_WAIT_CLOCK()-begin);
            pending[i].ticket=0;pending[i].complete=result;
            if(!result)profile.fallbacks++;
        }
        if(owned)return -1;
        /* A successor may write predecessor results. Retire BOTH before
           any invalidation or CPU commit, including partially retired pairs. */
        for(unsigned i=0;i<2;i++)if(pending[i].job) {
            if(!pending[i].complete)complete=0;
            sceKernelDcacheInvalidateRange(pending[i].job,pending[i].bytes);
            pending[i].job=NULL;
        }
        return complete;
    }
#else
    (void)blocking;
#endif
    return 0;
}
int pedestrian_me_poll(void){return pedestrian_collect(0);}
void pedestrian_me_cancel(void)
{
#ifdef __PSP__
    for(unsigned i=0;i<2;i++)if(pending[i].ticket)me_queue_cancel(pending[i].ticket);
#endif
}
int pedestrian_me_finish(void){return pedestrian_collect(1);}
int pedestrian_me_execute(int (*step)(void *),void *job,size_t bytes)
{return pedestrian_me_begin(step,job,bytes) && pedestrian_me_finish();}
