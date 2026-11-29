/* Real producer/wait and kernel consumer, with a write-back ME cache model.
   There is no host thread race simulation or claim about PSP timings. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define JGR_ME_HOST_TEST 1
#include "../src/me_protocol.h"
#include "../src/me.h"
static JgrMeShared mailbox;
static volatile JgrMeShared *shared=&mailbox;
static int online=1,suspended,exiting,fail_fence,freeze_worker;
static unsigned now,delays,retained,flushes,cpu_flushes;
static void run_one(void);
static void reset_cache(void);
static unsigned sceKernelGetSystemTimeLow(void){return now;}
static void sceKernelDelayThread(unsigned us){now+=us;delays++;if(!freeze_worker)run_one();}
static void sceKernelDcacheWritebackInvalidateRange(void *p,unsigned n)
{assert(!((uintptr_t)p&63) && !(n&63));}
static void sceKernelDcacheWritebackAll(void){cpu_flushes++;}
int me_available(void){return online && !suspended && !exiting && !shared->stop;}
int me_fence(void)
{if(fail_fence)return 0;reset_cache();shared->bg_state=JGR_ME_BG_CANCELLED;return 1;}
int me_stop(void)
{if(!me_fence())return 0;online=0;shared->stop=shared->stopped=1;return 1;}
#include "../src/me_queue.inc"
typedef struct {unsigned next,count,input,output;} Buffer;
static Buffer ram[9],cache[9];static unsigned valid[9],dirty[9];
static Buffer *buffer(unsigned id)
{assert(id<9);if(!valid[id]){cache[id]=ram[id];valid[id]=1;}dirty[id]=1;return cache+id;}
static int worker(int arg)
{Buffer *b=buffer((unsigned)arg);b->output+=b->input;b->next++;return b->next==b->count;}
static void reset_cache(void)
{memset(valid,0,sizeof valid);memset(dirty,0,sizeof dirty);retained=0;}
static void flush(void)
{for(unsigned i=0;i<9;i++){if(dirty[i])ram[i]=cache[i];valid[i]=dirty[i]=0;}flushes++;}
static int invoke(unsigned fn,unsigned arg)
{
    if(fn==1){Buffer *b=buffer(8);b->output=b->input*3;return (int)b->output;}
    assert(fn==(unsigned)(uintptr_t)worker);return worker((int)arg);
}
#define JGR_ME_WORK_CACHE flush
#define JGR_ME_WORK_CLOCK sceKernelGetSystemTimeLow
#define JGR_ME_WORK_INVOKE invoke
#define JGR_ME_WORK_QUEUE(address) (background_queue)
#include "../src/me_work.h"
static void run_one(void){jgr_me_work_step(shared,&retained);}
static int wait_for(unsigned ticket,unsigned expected_chunks)
{
    unsigned chunks,ticks,maximum;int result=me_queue_wait(ticket,&chunks,&ticks,&maximum);
    assert(chunks==expected_chunks);return result;
}
static void resume(void)
{suspended=exiting=fail_fence=freeze_worker=0;online=1;mailbox.stop=mailbox.stopped=0;}
int main(void)
{
    mailbox.init=1;
    /* Submit actor poses through the unchanged API, then pedestrians. */
    ram[0]=(Buffer){.count=3,.input=7};ram[1]=(Buffer){.count=4,.input=11};
    assert(me_background_begin(worker,0));unsigned pose=background_legacy;
    unsigned ped=me_queue_begin(worker,1);assert(ped && !delays && !ram[0].next && !ram[1].next);
    assert(!me_background_begin(worker,2)); /* original owner still has its ticket */
    run_one();run_one();assert(!ram[0].output);run_one();
    assert(ram[0].output==21 && !ram[1].next);
    unsigned a,b,c;assert(me_background_wait(&a,&b,&c)==1 && a==3 && !delays);
    assert(!wait_for(pose,0)); /* stale completion cannot release another owner */
    assert(wait_for(ped,4) && ram[1].output==44);
    unsigned before=flushes;for(unsigned i=0;i<10;i++)assert(!jgr_me_work_step(shared,&retained));
    assert(flushes==before && shared->bg_state==JGR_ME_BG_PENDING);
    /* Completed slots stay reserved until their own consumer joins. */
    unsigned tickets[JGR_ME_QUEUE_CAPACITY];
    for(unsigned i=0;i<JGR_ME_QUEUE_CAPACITY;i++){ram[i]=(Buffer){.count=i+1,.input=i+2};tickets[i]=me_queue_begin(worker,(int)i);assert(tickets[i]);}
    assert(!me_queue_begin(worker,0));
    for(unsigned i=0;i<36;i++)run_one();
    assert(!me_queue_begin(worker,0));
    for(int i=JGR_ME_QUEUE_CAPACITY-1;i>=0;i--)assert(wait_for(tickets[i],(unsigned)i+1));
    /* A prepared traffic result can outlive three newer consumers. The
       producer wraps to its DONE slot even though the other slots are free.
       Retire that ticket without waiting before dispatching more pedestrians;
       its private result remains valid after the transport slot is reused. */
    for(unsigned i=0;i<JGR_ME_QUEUE_CAPACITY;i++) {
        ram[i]=(Buffer){.count=1,.input=i+2};tickets[i]=me_queue_begin(worker,(int)i);assert(tickets[i]);
    }
    for(unsigned i=0;i<JGR_ME_QUEUE_CAPACITY;i++)run_one();
    for(unsigned i=1;i<JGR_ME_QUEUE_CAPACITY;i++)assert(wait_for(tickets[i],1));
    unsigned free_slots=0;
    for(unsigned i=0;i<JGR_ME_QUEUE_CAPACITY;i++)free_slots+=background_queue->entry[i].state==JGR_ME_QUEUE_FREE;
    assert(free_slots==JGR_ME_QUEUE_CAPACITY-1 && !me_queue_begin(worker,1));
    unsigned before_poll=delays;
    assert(me_queue_poll(tickets[0],&a,&b,&c)==1 && a==1 && delays==before_poll);
    ram[1]=(Buffer){.count=1,.input=9};unsigned reuse=me_queue_begin(worker,1);
    assert(reuse);
    assert(!me_queue_poll(tickets[0],&a,&b,&c)); /* stale ticket cannot free reuse */
    assert(wait_for(reuse,1) && ram[1].output==9 && ram[0].output==2);
    /* Reuse hot addresses and ring slots without stale inputs/completions. */
    for(unsigned iteration=0;iteration<100;iteration++) {
        ram[0]=(Buffer){.count=2,.input=iteration+1};unsigned ticket=me_queue_begin(worker,0);
        assert(ticket && !wait_for(ped,0));assert(wait_for(ticket,2));assert(ram[0].output==2*(iteration+1));
    }
    /* Audio arriving at every boundary wins over both queued jobs. */
    for(unsigned interrupt=0;interrupt<7;interrupt++) {
        ram[0]=(Buffer){.count=3,.input=5};ram[1]=(Buffer){.count=4,.input=9};
        unsigned first=me_queue_begin(worker,0),second=me_queue_begin(worker,1);assert(first && second);
        for(unsigned i=0;i<interrupt;i++)run_one();
        unsigned read=background_queue->read;
        ram[8]=(Buffer){.input=100+interrupt};mailbox.func=1;mailbox.start=1;mailbox.done=0;
        assert(jgr_me_work_step(shared,&retained)==1);
        assert(mailbox.done && ram[8].output==3*(100+interrupt) && background_queue->read==read);
        assert(wait_for(first,3) && wait_for(second,4));
        assert(ram[0].output==15 && ram[1].output==36);
    }
    /* Reset at every chunk boundary, including between independent jobs. */
    for(unsigned cut=0;cut<=7;cut++) {
        ram[0]=(Buffer){.count=3,.input=5};ram[1]=(Buffer){.count=4,.input=9};
        unsigned first=me_queue_begin(worker,0),second=me_queue_begin(worker,1);assert(first && second);
        for(unsigned i=0;i<cut;i++)run_one();
        suspended=1;fail_fence=1;
        if(cut<3)assert(me_queue_wait(first,&a,&b,&c)==-1);
        else if(cut<7)assert(me_queue_wait(second,&a,&b,&c)==-1);
        fail_fence=0;assert(me_fence());
        assert(wait_for(first,cut<3?cut:3)==(cut>=3));
        assert(wait_for(second,cut<3?0:cut-3)==(cut==7));
        resume();
        /* Cancelled jobs restart from immutable input, never partial output. */
        ram[0]=(Buffer){.count=3,.input=5};ram[1]=(Buffer){.count=4,.input=9};
        first=me_queue_begin(worker,0);second=me_queue_begin(worker,1);
        assert(first && second && wait_for(first,3) && wait_for(second,4));
    }
    /* Timeout needs a real fence; failed stop retains every borrowed slot. */
    ram[0]=(Buffer){.count=3,.input=7};unsigned first=me_queue_begin(worker,0);
    freeze_worker=fail_fence=1;assert(me_queue_wait(first,&a,&b,&c)==-1);
    assert(background_queue->entry[first&(JGR_ME_QUEUE_CAPACITY-1)].state==JGR_ME_QUEUE_PENDING);
    fail_fence=0;assert(!wait_for(first,0));resume();
    /* Idle sky work yields at each bounded chunk. A foreground wait never
       runs the rest of the sky, including when it arrives mid-job. */
    ram[2]=(Buffer){.count=20,.input=13};
    unsigned idle_flushes=cpu_flushes;
    unsigned idle=me_idle_begin_published(worker,2);assert(idle && cpu_flushes==idle_flushes);
    unsigned sleeps=delays;assert(me_idle_poll(idle)==-1 && delays==sleeps);
    assert(!me_idle_begin_published(worker,2) && cpu_flushes==idle_flushes);run_one();run_one();
    assert(retained==2 && !ram[2].next);
    ram[0]=(Buffer){.count=3,.input=7};first=me_queue_begin(worker,0);
    assert(wait_for(first,3) && ram[0].output==21);
    assert(ram[2].next==2 && ram[2].output==26); /* published at preemption */
    assert(me_idle_poll(idle)==-1);
    ram[8]=(Buffer){.input=17};mailbox.func=1;mailbox.start=1;mailbox.done=0;
    assert(jgr_me_work_step(shared,&retained)==1 && ram[8].output==51);
    sleeps=delays;me_idle_cancel(idle);assert(me_idle_poll(idle)==-1 && delays==sleeps);
    run_one();assert(!me_idle_poll(idle) && ram[2].next==2);
    /* Cancellation never publishes a partial sky as a successful result. */
    for(unsigned published=0;published<2;published++)for(unsigned cut=0;cut<=7;cut++) {
        ram[2]=(Buffer){.count=7,.input=19};idle_flushes=cpu_flushes;
        idle=published ? me_idle_begin_published(worker,2):me_idle_begin(worker,2);assert(idle);
        assert(cpu_flushes==idle_flushes+!published);
        for(unsigned i=0;i<cut;i++)run_one();
        me_idle_cancel(idle);run_one();assert(me_idle_poll(idle)==(cut==7));
        assert(ram[2].next==cut);
    }
    /* Nonblocking polling cannot turn a suspend into a fence/wait. The
       normal power owner must acknowledge physical reset first. */
    ram[2]=(Buffer){.count=7,.input=19};idle=me_idle_begin(worker,2);run_one();
    suspended=fail_fence=1;sleeps=delays;
    me_idle_cancel(idle);assert(me_idle_poll(idle)==-1 && delays==sleeps);
    fail_fence=0;assert(me_fence());assert(!me_idle_poll(idle));resume();
    ram[2]=(Buffer){.count=7,.input=19};idle=me_idle_begin(worker,2);
    assert(!me_idle_wait(idle)); /* teardown cancels and acknowledges ownership */
    ram[2]=(Buffer){.count=7,.input=19};idle=me_idle_begin(worker,2);
    freeze_worker=fail_fence=1;assert(me_idle_wait(idle)==-1);
    assert(background_queue->idle.state==JGR_ME_QUEUE_PENDING);
    fail_fence=0;assert(!me_idle_wait(idle));resume();
    /* Foreground cancellation publishes private progress before surrendering
       the slot, then advances to the next ticket. Poll never waits/fences. */
    for(unsigned cut=0;cut<=4;cut++) {
        ram[0]=(Buffer){.count=4,.input=7};ram[1]=(Buffer){.count=2,.input=11};
        first=me_queue_begin(worker,0);unsigned second=me_queue_begin(worker,1);assert(first && second);
        for(unsigned i=0;i<cut;i++)run_one();
        sleeps=delays;me_queue_cancel(first);
        if(cut<4) {
            suspended=fail_fence=1;
            assert(me_queue_poll(first,&a,&b,&c)==-1 && delays==sleeps);
            suspended=fail_fence=0;
            mailbox.func=1;mailbox.start=1;mailbox.done=0;
            assert(jgr_me_work_step(shared,&retained)==1); /* audio still wins */
            assert(me_queue_poll(first,&a,&b,&c)==-1);
            run_one();
        }
        assert(me_queue_poll(first,&a,&b,&c)==(cut==4) && a==cut && delays==sleeps);
        assert(ram[0].next==cut && ram[0].output==cut*7);
        assert(wait_for(second,2) && ram[1].output==22);
        me_queue_cancel(first);assert(!me_queue_poll(first,&a,&b,&c));
    }
    /* A previously cancelled ring slot must clear its cancellation bit. */
    for(unsigned i=0;i<8;i++) {
        ram[0]=(Buffer){.count=2,.input=9};first=me_queue_begin(worker,0);
        assert(first && wait_for(first,2) && ram[0].output==18);
    }
    ram[0]=(Buffer){.count=4,.input=7};first=me_queue_begin(worker,0);run_one();
    assert(me_fence());sleeps=delays;
    assert(!me_queue_poll(first,&a,&b,&c) && delays==sleeps);resume();
    /* Current-frame jobs preempt next-frame visuals at a chunk boundary.
       FIFO remains intact within the current-frame tier (movement -> view). */
    ram[0]=(Buffer){.count=5,.input=7};first=me_queue_begin_visual(worker,0);run_one();
    ram[1]=(Buffer){.count=2,.input=11};unsigned urgent=me_queue_begin(worker,1);
    ram[2]=(Buffer){.count=2,.input=13};unsigned successor=me_queue_begin(worker,2);
    assert(first && urgent && successor);run_one();
    assert(ram[0].next==1 && ram[0].output==7); /* preempted cache published */
    run_one();assert(ram[1].output==22 && !ram[2].output);
    assert(me_queue_poll(urgent,&a,&b,&c)==1 && a==2);
    run_one();run_one();assert(me_queue_poll(successor,&a,&b,&c)==1 && a==2);
    assert(ram[2].output==26 && ram[0].next==1);
    assert(wait_for(first,5) && ram[0].output==35);
    /* Cancellation is serviced ahead of new work, without invoking a
       dependent successor after its predecessor has been cancelled. */
    ram[0]=(Buffer){.count=5,.input=7};first=me_queue_begin_visual(worker,0);run_one();
    ram[1]=(Buffer){.count=2,.input=11};urgent=me_queue_begin(worker,1);
    me_queue_cancel(first);run_one();assert(!me_queue_poll(first,&a,&b,&c) && a==1);
    assert(wait_for(urgent,2) && ram[1].output==22);
    /* Explicitly published props retain visual priority and the same
       ownership protocol without flushing unrelated CPU cache lines. */
    unsigned published_before=cpu_flushes;
    ram[0]=(Buffer){.count=2,.input=17};first=me_queue_begin_visual_published(worker,0);
    assert(first && cpu_flushes==published_before && !background_queue->entry[first&7].priority);
    assert(wait_for(first,2) && ram[0].output==34);
    first=me_queue_begin_visual(worker,0);assert(first && cpu_flushes==published_before+1);
    me_queue_cancel(first);run_one();assert(!me_queue_poll(first,&a,&b,&c));
    /* Both halves must agree on the queue extension. An old helper leaves
       REQUEST intact; a new helper serving an old game sees zero and must
       never interpret memory following the smaller game's sky descriptor. */
    background_queue->shadow_protocol=JGR_ME_SHADOW_REQUEST;
    assert(!me_shadow_begin_published(worker,0));
    background_queue->shadow.state=JGR_ME_QUEUE_PENDING; /* unreachable poison job */
    background_queue->shadow_protocol=0;
    assert(!jgr_me_work_step(shared,&retained));
    ram[2]=(Buffer){.count=1,.input=5};idle=me_idle_begin(worker,2);
    assert(idle);run_one();assert(me_idle_poll(idle)==1 && ram[2].output==5);
    background_queue->shadow.state=JGR_ME_QUEUE_FREE;
    background_queue->shadow_protocol=JGR_ME_SHADOW_REQUEST;
    assert(!me_shadow_available());run_one();
    assert(me_shadow_available());
    /* Preempt a partially computed shadow at each boundary. Sky can acquire
       its own slot during the shadow and has first claim after queue work. */
    ram[3]=(Buffer){.count=4,.input=7};published_before=cpu_flushes;sleeps=delays;
    unsigned shadow=me_shadow_begin_published(worker,3);
    assert(shadow && cpu_flushes==published_before);
    assert(!me_shadow_begin_published(worker,3));run_one();
    ram[2]=(Buffer){.count=3,.input=5};idle=me_idle_begin(worker,2);
    assert(idle);run_one();assert(ram[3].next==1 && ram[3].output==7);
    ram[1]=(Buffer){.count=2,.input=11};unsigned visual=me_queue_begin_visual_published(worker,1);
    ram[0]=(Buffer){.count=2,.input=17};first=me_queue_begin(worker,0);
    assert(first && visual && me_shadow_poll(shadow)==-1);
    assert(me_queue_poll(visual,NULL,NULL,NULL)==-1);
    ram[8]=(Buffer){.input=17};mailbox.func=1;mailbox.start=1;mailbox.done=0;
    assert(jgr_me_work_step(shared,&retained)==1 && ram[8].output==51 && ram[2].next==1);
    run_one();run_one();assert(me_queue_poll(first,&a,&b,&c)==1 && ram[0].output==34);
    run_one();run_one();assert(me_queue_poll(visual,NULL,NULL,NULL)==1 && ram[1].output==22);
    assert(me_idle_poll(idle)==-1 && me_shadow_poll(shadow)==-1);
    run_one();run_one();assert(me_idle_poll(idle)==1 && ram[2].output==15);
    assert(ram[3].next==1 && me_shadow_poll(shadow)==-1);
    run_one();run_one();run_one();
    assert(me_shadow_poll(shadow)==1 && ram[3].output==28 && delays==sleeps);
    /* Cancel and physical reset at every possible boundary. Even if a
       suspend or stop is pending, only the external reset can retire an
       in-flight job when the worker cannot acknowledge its cancellation. */
    for(unsigned cut=0;cut<=4;cut++) {
        ram[3]=(Buffer){.count=4,.input=7};
        unsigned previous=shadow;shadow=me_shadow_begin_published(worker,3);assert(shadow);
        me_shadow_cancel(previous);assert(!me_shadow_poll(previous));
        for(unsigned i=0;i<cut;i++)run_one();
        me_shadow_cancel(shadow);
        if(cut<4){assert(me_shadow_poll(shadow)==-1 && !me_shadow_begin_published(worker,3));run_one();}
        assert(me_shadow_poll(shadow)==(cut==4) && ram[3].next==cut);
        ram[3]=(Buffer){.count=4,.input=9};shadow=me_shadow_begin_published(worker,3);assert(shadow);
        for(unsigned i=0;i<cut;i++)run_one();
        suspended=fail_fence=1;me_shadow_cancel(shadow);
        if(cut<4)assert(me_shadow_poll(shadow)==-1 && !me_shadow_begin_published(worker,3));
        fail_fence=0;assert(me_fence());assert(me_shadow_poll(shadow)==(cut==4));
        assert(delays==sleeps);resume();assert(!me_shadow_available());run_one();assert(me_shadow_available());
    }
    /* A released visual job can also be retired without timing its teardown. */
    ram[1]=(Buffer){.count=3,.input=4};visual=me_queue_begin_visual_published(worker,1);
    assert(visual);me_queue_cancel(visual);
    assert(me_queue_wait(visual,NULL,NULL,NULL)==0 && !ram[1].output);
    puts("ME queued ownership/publication/audio/cancellation checks passed");return 0;
}
