#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stddef.h>
#define JGR_TEST_POSE_TRANSPORT 1
static unsigned waits,delays,cancels,sequence,state;
static int full;
static void sceKernelDcacheWritebackInvalidateRange(void *p,size_t n)
{assert(!((uintptr_t)p&63) && !(n&63));}
static void sceKernelDcacheInvalidateRange(void *p,size_t n)
{assert(!((uintptr_t)p&63) && !(n&63));}
static void sceKernelDelayThread(unsigned us){(void)us;delays++;}
#include "../src/charpose.c"
unsigned me_queue_begin(int (*fn)(int),int arg)
{(void)fn;(void)arg;if(full)return 0;assert(!state);state=1;return ++sequence;}
int me_queue_poll(unsigned ticket,unsigned *a,unsigned *b,unsigned *c)
{assert(ticket==sequence);*a=*b=*c=0;if(state==1)return -1;int done=state==2;state=0;return done;}
void me_queue_cancel(unsigned ticket){assert(ticket==sequence);cancels++;}
int me_queue_wait(unsigned ticket,unsigned *a,unsigned *b,unsigned *c)
{waits++;state=3;return me_queue_poll(ticket,a,b,c);}
static void complete(void){while(!pose_job_step(pose_worker)){}state=2;}
int main(void)
{
    JgcHeader header={.n_chars=1};JgcChar model={.nbones=5};JgcBone bones[5]={0};
    for(unsigned i=0;i<5;i++)bones[i]=(JgcBone){.parent=-1,.pos={i,2,3},.scl={1,1,1}};
    Chars c={.h=&header,.chars=&model,.bones=bones};
    chars_pose_async_open();assert(pose_worker);
    chars_pose_frame_begin();chars_pose_prefetch(&c,0,0,0);chars_pose_submit();assert(pose_ticket);
    PoseJob immutable=*pose_worker;
    const float *local=chars_pose_locals(&c,&model,-1,0);assert(local && local[3]==0 && local[7]==2);
    assert(!waits && !delays && cancels && !memcmp(&immutable,pose_worker,sizeof immutable));
    /* A late job survives frame reset. The next frame uses current CPU
       requests, and cannot overwrite the worker until cancellation retires. */
    chars_pose_frame_begin();chars_pose_prefetch(&c,0,0,1);chars_pose_submit();
    assert(!pose_async && !memcmp(&immutable,pose_worker,sizeof immutable));
    assert(chars_pose_local(&c,&model,-1,1,4)[3]==4 && !waits);
    state=3;chars_pose_frame_begin();assert(!pose_ticket);
    chars_pose_prefetch(&c,0,0,2);chars_pose_submit();complete();
    assert(chars_pose_local(&c,&model,-1,2,4)[3]==4 && pose_result==pose_worker && pose_verify_status==1);
    assert(!waits && !delays);
    /* Queue pressure and reset both preserve exact current poses. */
    chars_pose_frame_begin();full=1;chars_pose_prefetch(&c,0,0,3);chars_pose_submit();
    assert(chars_pose_local(&c,&model,-1,3,4)[3]==4 && !pose_ticket);full=0;
    chars_pose_frame_begin();chars_pose_prefetch(&c,0,0,4);chars_pose_submit();state=3;
    assert(chars_pose_local(&c,&model,-1,4,4)[3]==4 && pose_result==&pose_job && !waits);
    chars_pose_frame_begin();chars_pose_prefetch(&c,0,0,5);chars_pose_submit();
    chars_pose_forget();assert(waits==1 && !pose_ticket && !pose_count);
    chars_pose_async_close();assert(!pose_worker);
    puts("pose transport checks passed: current fallback, frame reset, completion, full queue, asset fence");
    return 0;
}
