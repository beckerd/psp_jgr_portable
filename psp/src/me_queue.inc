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
    if(background_queue->idle.state==JGR_ME_QUEUE_PENDING)
        background_queue->idle.state=JGR_ME_QUEUE_CANCELLED;
    if(background_queue->shadow.state==JGR_ME_QUEUE_PENDING)
        background_queue->shadow.state=JGR_ME_QUEUE_CANCELLED;
    background_queue->read=background_queue->write;
}
static int background_prepare(void)
{
    if(!me_available())return 0;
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
        background_queue->shadow_protocol=JGR_ME_SHADOW_REQUEST;
        shared->bg_func=0;shared->bg_param=(unsigned)(uintptr_t)background_queue;
        JGR_ME_SYNC();shared->bg_state=JGR_ME_BG_PENDING;
    }
    return 1;
}
static unsigned queue_begin(int (*chunk)(int),int argument,unsigned priority,int published)
{
    if(!chunk || !background_prepare())return 0;
    if(background_queue->write-background_queue->read>=JGR_ME_QUEUE_CAPACITY)return 0;
    unsigned index=background_queue->write&(JGR_ME_QUEUE_CAPACITY-1u);
    volatile JgrMeQueueEntry *e=background_queue->entry+index;
    if(e->state!=JGR_ME_QUEUE_FREE)return 0;
    background_sequence+=JGR_ME_QUEUE_CAPACITY;
    if(!background_sequence)background_sequence=JGR_ME_QUEUE_CAPACITY;
    unsigned ticket=background_sequence|index;
    /* Publish assets and the caller's isolated job before the uncached tail. */
    if(!published)sceKernelDcacheWritebackAll();
    e->ticket=ticket;e->function=(unsigned)(uintptr_t)chunk;e->argument=(unsigned)argument;
    e->chunks=e->ticks=e->maximum=e->cancel=0;e->priority=priority;e->state=JGR_ME_QUEUE_PENDING;
    JGR_ME_SYNC();background_queue->write++;return ticket;
}
unsigned me_queue_begin(int (*chunk)(int),int argument)
{return queue_begin(chunk,argument,1,0);}
unsigned me_queue_begin_visual(int (*chunk)(int),int argument)
{return queue_begin(chunk,argument,0,0);}
unsigned me_queue_begin_visual_published(int (*chunk)(int),int argument)
{return queue_begin(chunk,argument,0,1);}
static unsigned optional_begin(volatile JgrMeQueueEntry *e,int (*chunk)(int),int argument,int published)
{
    if(e->state!=JGR_ME_QUEUE_FREE)return 0;
    background_sequence+=JGR_ME_QUEUE_CAPACITY;
    if(!background_sequence)background_sequence=JGR_ME_QUEUE_CAPACITY;
    if(!published)sceKernelDcacheWritebackAll();
    e->ticket=background_sequence;e->function=(unsigned)(uintptr_t)chunk;e->argument=(unsigned)argument;
    e->chunks=e->ticks=e->maximum=e->cancel=0;
    JGR_ME_SYNC();e->state=JGR_ME_QUEUE_PENDING;return e->ticket;
}
unsigned me_idle_begin(int (*chunk)(int),int argument)
{
    if(!chunk || !background_prepare())return 0;
    return optional_begin(&background_queue->idle,chunk,argument,0);
}
unsigned me_idle_begin_published(int (*chunk)(int),int argument)
{
    if(!chunk || !background_prepare())return 0;
    return optional_begin(&background_queue->idle,chunk,argument,1);
}
int me_shadow_available(void)
{return background_prepare() && background_queue->shadow_protocol==JGR_ME_SHADOW_READY;}
unsigned me_shadow_begin_published(int (*chunk)(int),int argument)
{
    if(!chunk || !me_shadow_available())return 0;
    return optional_begin(&background_queue->shadow,chunk,argument,1);
}
static int optional_poll(volatile JgrMeQueueEntry *e,unsigned ticket)
{
    if(e->ticket!=ticket || e->state==JGR_ME_QUEUE_FREE)return 0;
    if(e->state==JGR_ME_QUEUE_PENDING) {
        if(shared->bg_state==JGR_ME_BG_CANCELLED || shared->stopped)background_cancel();
        else return -1;
    }
    JGR_ME_SYNC();int result=e->state==JGR_ME_QUEUE_DONE;
    e->state=JGR_ME_QUEUE_FREE;return result;
}
static void optional_cancel(volatile JgrMeQueueEntry *e,unsigned ticket)
{
    if(e->ticket==ticket && e->state==JGR_ME_QUEUE_PENDING){e->cancel=1;JGR_ME_SYNC();}
}
int me_idle_poll(unsigned ticket)
{return ticket && background_queue ? optional_poll(&background_queue->idle,ticket):0;}
void me_idle_cancel(unsigned ticket)
{if(ticket && background_queue)optional_cancel(&background_queue->idle,ticket);}
int me_shadow_poll(unsigned ticket)
{return ticket && background_queue ? optional_poll(&background_queue->shadow,ticket):0;}
void me_shadow_cancel(unsigned ticket)
{if(ticket && background_queue)optional_cancel(&background_queue->shadow,ticket);}
int me_idle_wait(unsigned ticket)
{
    unsigned begin=sceKernelGetSystemTimeLow();int result;
    me_idle_cancel(ticket);
    while((result=me_idle_poll(ticket))<0) {
        if(suspended || exiting || sceKernelGetSystemTimeLow()-begin>100000u) {
            if(!me_stop())return -1;
        } else sceKernelDelayThread(50);
    }
    return result;
}
int me_queue_poll(unsigned ticket,unsigned *chunks,unsigned *ticks,unsigned *maximum)
{
    if(chunks)*chunks=*ticks=*maximum=0;
    if(!ticket || !background_queue)return 0;
    volatile JgrMeQueueEntry *e=background_queue->entry+(ticket&(JGR_ME_QUEUE_CAPACITY-1u));
    if(e->ticket!=ticket || e->state==JGR_ME_QUEUE_FREE)return 0;
    if(e->state==JGR_ME_QUEUE_PENDING) {
        if(shared->bg_state==JGR_ME_BG_CANCELLED || shared->stopped)background_cancel();
        else return -1;
    }
    JGR_ME_SYNC();
    if(chunks){*chunks=e->chunks;*ticks=e->ticks;*maximum=e->maximum;}
    int complete=e->state==JGR_ME_QUEUE_DONE;e->state=JGR_ME_QUEUE_FREE;return complete;
}
void me_queue_cancel(unsigned ticket)
{
    if(!ticket || !background_queue)return;
    volatile JgrMeQueueEntry *e=background_queue->entry+(ticket&(JGR_ME_QUEUE_CAPACITY-1u));
    if(e->ticket==ticket && e->state==JGR_ME_QUEUE_PENDING){e->cancel=1;JGR_ME_SYNC();}
}
int me_queue_wait(unsigned ticket,unsigned *chunks,unsigned *ticks,unsigned *maximum)
{
    if(chunks)*chunks=*ticks=*maximum=0;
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
    JGR_ME_SYNC();
    if(chunks){*chunks=e->chunks;*ticks=e->ticks;*maximum=e->maximum;}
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
