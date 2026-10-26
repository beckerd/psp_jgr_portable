/* Exercise the real adapter's asynchronous branches with controlled queue
   outcomes. The shared queue/cache protocol has its own fault-injection test. */
#define JGR_TEST_ACTOR_TRANSPORT 1
#define JGR_TEST_ACTOR_LIST 1
static unsigned list_remaining=1024u*1024u;
unsigned gfx_list_available(void){return list_remaining;}
#include <assert.h>
#include <stdint.h>
static unsigned delays,invalidations,now,polls,cancels,waits;
static int online=1,full,status=-1,failed_fence;
static void sceKernelDcacheWritebackRange(const void *p,unsigned n)
{assert(!((uintptr_t)p&63) && !(n&63));}
static void sceKernelDcacheWritebackInvalidateRange(void *p,unsigned n)
{assert(!((uintptr_t)p&63) && !(n&63));}
static void sceKernelDcacheInvalidateRange(void *p,unsigned n)
{assert(!((uintptr_t)p&63) && !(n&63));invalidations++;}
static void sceKernelDelayThread(unsigned n){delays++;now+=n;failed_fence=0;}
#define main actor_equivalence_main
#include "actor_render.c"
#undef main
int me_available(void){return online;}
unsigned me_queue_begin(int (*fn)(int),int arg)
{(void)fn;(void)arg;status=-1;return online && !full ? 17:0;}
int me_queue_poll(unsigned ticket,unsigned *a,unsigned *b,unsigned *c)
{assert(ticket==17);*a=*b=*c=0;polls++;return status;}
void me_queue_cancel(unsigned ticket){assert(ticket==17);cancels++;if(status<0)status=0;}
int me_queue_wait(unsigned ticket,unsigned *a,unsigned *b,unsigned *c)
{assert(ticket==17);*a=*b=*c=0;waits++;return failed_fence ? -1:status;}
int main(void)
{
    unsigned char pixels[2048]={0};float radius=4,root[16];m_ident(root);
    JgcHeader h={.magic="JGC2",.n_chars=1,.n_bones=1,.n_batches=1,.n_verts=3,.n_idx=3,.n_tex=1};
    JgcChar model={.nbones=1};JgcTex texture={.w=32,.h=16,.off_pix=1024};
    JgcBone bone={.parent=-1,.scl={1,1,1},.nbatch=1};JgcBatch batch={.n_vert=3,.n_idx=3};
    SkinVert vertices[3]={0};unsigned short indices[3]={0,1,2};
    Chars c={.h=&h,.chars=&model,.bones=&bone,.batch=&batch,.tex=&texture,.base=pixels,
        .verts=(void *)vertices,.idx=indices,.vert_stride=28,.render_radius=&radius};
    chars_frame_begin();record_reset();list_remaining=64u*1024u;
    assert(!chars_actor_me_prepare(&c,&c,0,root,0,0) && !actor_me_count && !gu_used);
    chars_frame_end();list_remaining=1024u*1024u;
    for(unsigned scenario=0;scenario<6;scenario++) {
        chars_frame_begin();record_reset();online=scenario!=0;full=scenario==1;
        unsigned before_wait=waits,before_delay=delays,before_inval=invalidations;
        assert(chars_actor_me_prepare(&c,&c,0,root,0,0)==online);
        chars_actor_me_kick();assert(!draw_calls && waits==before_wait);
        if(scenario==3){while(!actor_render_step(&actor_me_job)){}status=1;}
        if(scenario==4)status=0; /* physical reset/cancel fenced by queue */
        assert(chars_actor_me_draw(&c,&c,0,root,0,0)==(scenario==3));
        assert(waits==before_wait && delays==before_delay); /* draw never joins */
        if(scenario<3 || scenario==5)assert(invalidations==before_inval);
        if(scenario!=3)chars_draw_one_xf(&c,0,root,0,0);
        assert(draw_calls==1);
        if(scenario==2) {
            chars_actor_me_finish();assert(waits==before_wait && delays==before_delay);
            assert(!actor_me_ticket); /* next pedestrian ticket is unblocked */
        }
        if(scenario==5) {
            /* A failed fence cannot release the output or bank; retry at
               teardown until the physical worker is no longer its owner. */
            failed_fence=1;forget_packets(&c);assert(delays==before_delay+1);
        } else chars_frame_end();
        assert(!actor_me_ticket && !actor_me_count);
    }
    assert(cancels==2 && polls==5 && waits==2);forget_packets(&c);
    puts("actor transport checks passed: offline/full/late/complete/reset/failed fence");return 0;
}
