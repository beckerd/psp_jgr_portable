/* Included by the game transport and its host fault-injection fixture. The
   existing single-job API is an owner of one ticket, so the CPU pose sampler
   and native setup ABI need no changes. */
#include "me_queue.h"
#include "pedestrian_memory.h"
static JgrMeQueue background_queue_mem;
static volatile JgrMeQueue *background_queue;
static unsigned background_sequence,background_legacy;
/* Reserve 256 bytes for pedestrian_me.c and 64 for queue pointer/sequence
   bookkeeping, including alignment gaps between object-file BSS sections. */
typedef char MeQueueBudget[(sizeof background_queue_mem+64+256<=PED_TRANSPORT_WORK_BYTES)?1:-1];
static void background_cancel(void)
{
    /* Only after physical reset. Completed slots remain independently valid. */
    for(unsigned i=0;i<JGR_ME_QUEUE_CAPACITY;i++)
        if(background_queue->entry[i].state==JGR_ME_QUEUE_PENDING)
            background_queue->entry[i].state=JGR_ME_QUEUE_CANCELLED;
    background_queue->read=background_queue->write;
}
unsigned me_queue_begin(int (*chunk)(int),int argument)
{
    if(!chunk || !me_available())return 0;
    if(!background_queue) {
        sceKernelDcacheWritebackInvalidateRange(&background_queue_mem,sizeof background_queue_mem);
#ifdef JGR_ME_HOST_TEST
        background_queue=&background_queue_mem;
#else
        background_queue=(volatile JgrMeQueue *)((uintptr_t)&background_queue_mem|0x40000000u);
#endif
    }
    if(shared->bg_state!=JGR_ME_BG_PENDING) {
        /* Boot/reset acknowledgements fence the old consumer before rearm. */
        background_cancel();
        shared->bg_func=0;shared->bg_param=(unsigned)(uintptr_t)background_queue;
        JGR_ME_SYNC();shared->bg_state=JGR_ME_BG_PENDING;
    }
    unsigned index=background_queue->write&(JGR_ME_QUEUE_CAPACITY-1u);
    volatile JgrMeQueueEntry *e=background_queue->entry+index;
    if(e->state!=JGR_ME_QUEUE_FREE)return 0;
    background_sequence+=JGR_ME_QUEUE_CAPACITY;
    if(!background_sequence)background_sequence=JGR_ME_QUEUE_CAPACITY;
    unsigned ticket=background_sequence|index;
    /* Publish assets and the caller's isolated job before the uncached tail. */
    sceKernelDcacheWritebackAll();
    e->ticket=ticket;e->function=(unsigned)(uintptr_t)chunk;e->argument=(unsigned)argument;
    e->chunks=e->ticks=e->maximum=0;e->state=JGR_ME_QUEUE_PENDING;
    JGR_ME_SYNC();background_queue->write++;return ticket;
}
int me_queue_wait(unsigned ticket,unsigned *chunks,unsigned *ticks,unsigned *maximum)
{
    *chunks=*ticks=*maximum=0;
    if(!ticket || !background_queue)return 0;
    volatile JgrMeQueueEntry *e=background_queue->entry+(ticket&(JGR_ME_QUEUE_CAPACITY-1u));
    if(e->ticket!=ticket || e->state==JGR_ME_QUEUE_FREE)return 0;
    unsigned begin=sceKernelGetSystemTimeLow();
    while(e->state==JGR_ME_QUEUE_PENDING) {
        if(shared->bg_state==JGR_ME_BG_CANCELLED || shared->stopped) {background_cancel();break;}
        if(suspended || exiting) {if(!me_fence())return -1;background_cancel();break;}
        if(sceKernelGetSystemTimeLow()-begin>100000u) {
            if(!me_stop())return -1;
            background_cancel();break;
        }
        sceKernelDelayThread(50);
    }
    JGR_ME_SYNC();*chunks=e->chunks;*ticks=e->ticks;*maximum=e->maximum;
    int complete=e->state==JGR_ME_QUEUE_DONE;
    e->state=JGR_ME_QUEUE_FREE;return complete;
}
int me_background_begin(int (*chunk)(int),int arg)
{
    if(background_legacy)return 0;
    background_legacy=me_queue_begin(chunk,arg);return background_legacy!=0;
}
int me_background_wait(unsigned *chunks,unsigned *ticks,unsigned *max_ticks)
{
    int result=me_queue_wait(background_legacy,chunks,ticks,max_ticks);
    if(result>=0)background_legacy=0;
    return result;
}
