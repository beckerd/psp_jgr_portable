#ifndef JGR_ME_WORK_H
#define JGR_ME_WORK_H
#include "me_protocol.h"
#include "me_queue.h"
#include <stdint.h>
#ifndef JGR_ME_WORK_QUEUE
#define JGR_ME_WORK_QUEUE(address) ((volatile JgrMeQueue *)(uintptr_t)(address))
#endif
/* A background batch owns its inputs/results until DONE or a physical reset.
   Keep its cache between bounded chunks. Audio still wins at every boundary;
   switching lanes publishes private progress and invalidates incoming inputs.
   CACHE/INVOKE/CLOCK are supplied by the kernel or the host ownership test. */
static inline unsigned jgr_me_work_step(volatile JgrMeShared *m,unsigned *retained)
{
    unsigned lane=jgr_me_work_lane(m);
    if(lane==1) {
        m->start=0;JGR_ME_WORK_CACHE();
        m->result=JGR_ME_WORK_INVOKE(m->func,m->param);
        JGR_ME_WORK_CACHE();*retained=0;JGR_ME_SYNC();m->alive++;m->done=1;
    } else if(lane==2) {
        /* A zero function selects the persistent queue. An empty queue is
           idle, not a completed job: appending work cannot race a shutdown.
           Each ticket publishes independently before the next job starts. */
        if(!m->bg_func) {
            volatile JgrMeQueue *q=JGR_ME_WORK_QUEUE(m->bg_param);
            /* Retire holes left by higher-priority jobs, without crossing a
               pending owner. The producer never advances more than capacity. */
            while(q->read!=q->write &&
                  q->entry[q->read&(JGR_ME_QUEUE_CAPACITY-1u)].state!=JGR_ME_QUEUE_PENDING)q->read++;
            unsigned selected=q->read,rank=0,found=0;
            for(unsigned at=q->read,end=q->write;at!=end;at++) {
                volatile JgrMeQueueEntry *candidate=q->entry+(at&(JGR_ME_QUEUE_CAPACITY-1u));
                if(candidate->state!=JGR_ME_QUEUE_PENDING)continue;
                unsigned value=candidate->cancel ? 3u:candidate->priority+1u;
                if(!found || value>rank){found=1;rank=value;selected=at;}
            }
            volatile JgrMeQueueEntry *e=found ?
                q->entry+(selected&(JGR_ME_QUEUE_CAPACITY-1u)):&q->idle;
            /* Track the actual slot: preempting a visual for another queue
               job must publish its dirty cache, just like an audio switch. */
            unsigned owner=found ? 3u+(selected&(JGR_ME_QUEUE_CAPACITY-1u)):2u;
            if(!found && e->state!=JGR_ME_QUEUE_PENDING) {
                /* Only a negotiated game has storage past the sky slot. */
                if(q->shadow_protocol==JGR_ME_SHADOW_REQUEST)q->shadow_protocol=JGR_ME_SHADOW_READY;
                if(q->shadow_protocol!=JGR_ME_SHADOW_READY)return 0;
                e=&q->shadow;
                if(e->state!=JGR_ME_QUEUE_PENDING)return 0;
                owner=3u+JGR_ME_QUEUE_CAPACITY;
            }
            if(*retained!=owner)JGR_ME_WORK_CACHE();
            if(e->cancel) {
                JGR_ME_WORK_CACHE();*retained=0;
                if(found && selected==q->read)q->read++;
                JGR_ME_SYNC();
                e->state=JGR_ME_QUEUE_CANCELLED;return lane;
            }
            unsigned begin=JGR_ME_WORK_CLOCK();
            int done=JGR_ME_WORK_INVOKE(e->function,e->argument);
            unsigned elapsed=JGR_ME_WORK_CLOCK()-begin;
            e->ticks+=elapsed;if(elapsed>e->maximum)e->maximum=elapsed;
            e->chunks++;*retained=done ? 0:owner;
            if(done) {
                JGR_ME_WORK_CACHE();if(found && selected==q->read)q->read++;JGR_ME_SYNC();
                e->state=JGR_ME_QUEUE_DONE; /* final access: CPU may retire/reuse this slot */
            }
            return lane;
        }
        if(!*retained)JGR_ME_WORK_CACHE();
        unsigned begin=JGR_ME_WORK_CLOCK();
        int done=JGR_ME_WORK_INVOKE(m->bg_func,m->bg_param);
        unsigned elapsed=JGR_ME_WORK_CLOCK()-begin;
        m->bg_cycles+=elapsed;if(elapsed>m->bg_max_cycles)m->bg_max_cycles=elapsed;
        m->bg_chunks++;*retained=!done;
        if(done){JGR_ME_WORK_CACHE();JGR_ME_SYNC();m->bg_state=JGR_ME_BG_DONE;}
    }
    return lane;
}
#endif
