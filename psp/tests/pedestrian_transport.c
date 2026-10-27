#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#define __PSP__ 1
#define JGR_TEST_PSPKERNEL_H 1
static unsigned clock_us,prepared,invalidated,delays;
static int online=1,busy,unfenced,reset_after=-1,executed;
static struct {void *p;size_t n;} publication[64];
static struct {int (*step)(int);int arg,state;} queued[2]; /* pending/done/cancelled = 1/2/3 */
static unsigned sceKernelGetSystemTimeLow(void){return ++clock_us;}
static void sceKernelDelayThread(unsigned us){(void)us;delays++;}
static void sceKernelDcacheWritebackInvalidateRange(void *p,size_t n)
{
    assert(!((size_t)p&63) && !(n&63) && prepared<64);
    publication[prepared].p=p;publication[prepared++].n=n;
}
static void sceKernelDcacheInvalidateRange(void *p,size_t n)
{
    /* A chained job can still write its predecessor: BOTH tickets must be
       retired before invalidation makes either result visible to the CPU. */
    assert(!queued[0].state && !queued[1].state);
    unsigned i=prepared;while(i && publication[i-1].p!=p)i--;
    assert(i && publication[i-1].n==n);invalidated++;
}
#include "../src/pedestrian_me.c"
int me_available(void){return online;}
unsigned me_queue_begin(int (*fn)(int),int arg)
{
    assert(arg>=0 && arg<2 && !queued[arg].state);
    if(busy)return 0;
    queued[arg].step=fn;queued[arg].arg=arg;queued[arg].state=1;return arg+1;
}
static void worker_step(void)
{
    if(reset_after>=0 && executed>=reset_after) {
        for(unsigned i=0;i<2;i++)if(queued[i].state==1)queued[i].state=3;
        return;
    }
    for(unsigned i=0;i<2;i++)if(queued[i].state==1) {
        executed++;if(queued[i].step(queued[i].arg))queued[i].state=2;
        return;
    }
}
int me_queue_wait(unsigned ticket,unsigned *chunks,unsigned *ticks,unsigned *maximum)
{
    assert(ticket>=1 && ticket<=2 && queued[ticket-1].state);
    *chunks=*ticks=*maximum=0;
    if(unfenced){unfenced--;worker_step();return -1;}
    while(queued[ticket-1].state==1){worker_step();(*chunks)++;}
    int done=queued[ticket-1].state==2;queued[ticket-1].state=0;return done;
}
int me_queue_poll(unsigned ticket,unsigned *a,unsigned *b,unsigned *c)
{
    *a=*b=*c=0;assert(ticket && ticket<=2);
    if(queued[ticket-1].state==1)return -1;
    int done=queued[ticket-1].state==2;queued[ticket-1].state=0;return done;
}
void me_queue_cancel(unsigned ticket)
{assert(ticket && ticket<=2);if(queued[ticket-1].state==1)queued[ticket-1].state=3;}
typedef struct {unsigned next,count,value,sum;} __attribute__((aligned(64))) Job;
typedef struct {Job *input;unsigned next,count;} __attribute__((aligned(64))) View;
static int step(void *arg)
{Job *j=arg;if(j->next<j->count){j->sum+=j->value;j->next++;}return j->next==j->count;}
static int view_step(void *arg)
{
    View *v=arg;assert(v->input->next==v->input->count);
    if(v->next<v->count){v->input->sum+=3;v->next++;}return v->next==v->count;
}
int main(void)
{
    Job job={.count=8,.value=7},other={.count=1,.value=100};
    assert(!pedestrian_me_chain(step,&other,sizeof other));
    assert(pedestrian_me_begin(step,&job,sizeof job) && job.next==0 && invalidated==0);
    assert(!pedestrian_me_begin(step,&other,sizeof other));
    unfenced=3;assert(pedestrian_me_finish() && job.sum==56 && job.next==8 && delays==3 && invalidated==1);
    assert(other.next==0 && !pedestrian_me_finish());
    job=(Job){.count=8,.value=11};reset_after=2;executed=0;unfenced=2;
    assert(pedestrian_me_begin(step,&job,sizeof job));assert(!pedestrian_me_finish());
    assert(job.next==2 && invalidated==2 && delays==5);
    job.next=job.sum=0;while(!step(&job)){}assert(job.sum==88);
    reset_after=-1;online=0;assert(!pedestrian_me_begin(step,&job,sizeof job));
    online=1;busy=1;assert(!pedestrian_me_begin(step,&job,sizeof job));
    busy=0;pedestrian_me_mode(0);assert(!pedestrian_me_begin(step,&job,sizeof job));
    pedestrian_me_mode(1);job=(Job){.count=2,.value=3};assert(pedestrian_me_execute(step,&job,sizeof job) && job.sum==6);
    for(int fail=0;fail<=12;fail++) {
        job=(Job){.count=8,.value=7};View view={.input=&job,.count=4};executed=0;reset_after=fail;
        unsigned p=prepared,inv=invalidated;
        assert(pedestrian_me_begin(step,&job,sizeof job));
        assert(pedestrian_me_chain(view_step,&view,sizeof view));
        assert(!pedestrian_me_chain(step,&other,sizeof other));
        assert(prepared==p+2 && publication[p].p==&job && publication[p+1].p==&view);
        assert(job.next==0 && view.next==0 && invalidated==inv);
        int completed=pedestrian_me_finish();assert(completed==(fail==12) && invalidated==inv+2);
        if(!completed){job.next=job.sum=view.next=0;while(!step(&job)){}while(!view_step(&view)){}}
        assert(job.sum==68 && view.next==4);
    }
    /* Predecessor already completed while CPU computed the camera. It stays
       owned, and its successor can consume its results without a CPU wait. */
    job=(Job){.count=8,.value=7};View view={.input=&job,.count=4};executed=0;reset_after=-1;
    assert(pedestrian_me_begin(step,&job,sizeof job));while(queued[0].state==1)worker_step();
    unsigned inv=invalidated;assert(pedestrian_me_chain(view_step,&view,sizeof view));
    while(queued[1].state==1)worker_step();assert(invalidated==inv && job.sum==68);
    unfenced=2;assert(pedestrian_me_finish() && invalidated==inv+2);
    /* Queue-full successor leaves the first ticket live until normal finish. */
    job=(Job){.count=8,.value=7};view=(View){.input=&job,.count=4};
    assert(pedestrian_me_begin(step,&job,sizeof job));busy=1;
    assert(!pedestrian_me_chain(view_step,&view,sizeof view));busy=0;
    assert(pedestrian_me_finish() && job.sum==56);while(!view_step(&view)){}assert(job.sum==68);
    puts("pedestrian asynchronous transport/fence checks passed");return 0;
}
