#include <assert.h>
#include <stdint.h>
#include "../src/charanim.h"
#define JGR_TEST_VISUAL_PIPELINE 1
#define JGR_TEST_PEDESTRIAN_PIPELINE 1
static unsigned waits,delays,sequence,status[256],cancelled[256];
static int full,online=1;
static void sceKernelDcacheWritebackInvalidateRange(void *p,unsigned n)
{assert(!((uintptr_t)p&63) && !(n&63));}
static void sceKernelDcacheInvalidateRange(void *p,unsigned n)
{assert(!((uintptr_t)p&63) && !(n&63));}
static void sceKernelDelayThread(unsigned us){(void)us;delays++;}
static void test_pipeline(Chars *);
#define main pedestrian_reference_main
#include "pedestrian_render.c"
#undef main
unsigned me_queue_begin_visual(int (*fn)(int),int arg)
{(void)fn;(void)arg;if(full || !online)return 0;assert(sequence<255);status[++sequence]=1;return sequence;}
int me_queue_poll(unsigned ticket,unsigned *a,unsigned *b,unsigned *c)
{assert(ticket && ticket<=sequence);*a=*b=*c=0;return status[ticket]==1 ? -1:status[ticket]==2;}
void me_queue_cancel(unsigned ticket){assert(ticket && ticket<=sequence);cancelled[ticket]=1;}
int me_queue_wait(unsigned ticket,unsigned *a,unsigned *b,unsigned *c)
{waits++;status[ticket]=3;return me_queue_poll(ticket,a,b,c);}
static void pedestrian_frame(void)
{chars_frame_begin();gu_used=calls=check_mode=0;memset(&gu,0,sizeof gu);chars_ped_me_early_begin();}
static void queue_ped(Chars *c,const void *id,float x,float opacity)
{
    CharPedestrianAnimation animation={0};
    assert(chars_draw_street_me(id,c,0,x,2,3,.73f,0,opacity,&animation,NULL,240));
}
/* Use the same early queue, ordinary draw retry and late submit as npcs_draw.
   The first 109 identities stay on screen throughout these three frames. */
static void test_crowd_limit(Chars *c)
{
    unsigned char identities[111];
    unsigned previous=0;
    CharPedestrianAnimation animation={0};
    unsigned waits_before=waits, delays_before=delays;
    assert(chars_me_pipeline_open(256u*1024u));
    for(unsigned count=109;count<=111;count++) {
        unsigned accepted=count<110 ? count:110;
        pedestrian_frame();
        for(unsigned i=0;i<count;i++) {
            int queued=chars_draw_street_me(&identities[i],c,0,(float)i,2,3,.73f,0,1,&animation,NULL,240);
            assert(queued==(i<accepted));
        }
        assert(ped_me_count==accepted && !calls);
        chars_ped_me_kick();
        MeVisualSlot *slot=visual_write();
        assert(slot && slot->ped_ticket && slot->ped_count==accepted);
        assert(slot->ped_identity[accepted-1]==&identities[accepted-1]);
        chars_ped_me_continue();
        for(unsigned i=accepted;i<count;i++) {
            assert(!chars_draw_street_me(&identities[i],c,0,(float)i,2,3,.73f,0,1,&animation,NULL,240));
            chars_draw_pedestrian(c,0,(float)i,2,3,.73f,0,0,1,NULL,240);
        }
        assert(calls==2*(count-accepted));
        unsigned ready=me_visual.totals[2], misses=me_visual.totals[4];
        chars_ped_me_kick();chars_ped_me_submit();
        assert(calls==2*count && me_visual.totals[2]-ready==previous);
        assert(me_visual.totals[4]-misses==accepted-previous);
        assert(waits==waits_before && delays==delays_before);
        chars_frame_end();
        while(!ped_render_step(&slot->ped)){}
        status[slot->ped_ticket]=2;
        previous=accepted;
    }
    visual_poll(visual_write());
    chars_me_pipeline_close();
}

static void test_pipeline(Chars *c)
{
    unsigned identities[2]={0};
    assert(chars_me_pipeline_open(256u*1024u));pedestrian_frame();
    queue_ped(c,identities,1,1);queue_ped(c,identities+1,5,.43f);chars_ped_me_kick();
    MeVisualSlot *first=visual_write();assert(first->ped_ticket && first->ped_count==2);
    PedMeJob immutable=first->ped;
    chars_ped_me_submit();assert(calls==4 && !waits && !delays);
    assert(!memcmp(&immutable,&first->ped,sizeof immutable)); /* CPU fallback is independent */
    chars_frame_end();while(!ped_render_step(&first->ped)){}status[first->ped_ticket]=2;
    /* Poison the old frame arena: worker plans and outputs must all survive. */
    memset(gu_memory,0xcd,sizeof gu_memory);
    pedestrian_frame();queue_ped(c,identities+1,6,.43f);queue_ped(c,identities,2,1);chars_ped_me_kick();
    assert(visual_ped_result(identities+1,ped_me_job.entry,0)==first->ped.entry+1);
    assert(visual_ped_result(identities,ped_me_job.entry+1,1)==first->ped.entry);
    PedMeEntry changed=ped_me_job.entry[0];
    changed.animation.route++;
    assert(!visual_ped_result(identities+1,&changed,1)); /* same index, different pose state */
    unsigned char completed[512*24];const PedNativePlan *p=(const void *)first->ped.entry[0].plan;
    memcpy(completed,first->ped.entry[0].out,p->nvertices*24u);
    unsigned misses=me_visual.totals[4];chars_ped_me_submit();
    assert(calls==4 && misses==me_visual.totals[4] && !waits && !delays);
    assert(!memcmp(completed,first->ped.entry[0].out,p->nvertices*24u));
    MeVisualSlot *second=visual_write();unsigned pending=second->ped_ticket;
    chars_frame_end();pedestrian_frame();queue_ped(c,identities,3,1);chars_ped_me_kick();
    chars_ped_me_submit();assert(calls==2 && me_visual.totals[4]==misses+1);
    chars_frame_end();pedestrian_frame();assert(cancelled[pending] && second->ped_ticket==pending);
    assert(visual_write()==NULL && !waits && !delays); /* both buffers still owned */
    status[pending]=3;visual_poll(second);assert(!second->ped_ticket);
    chars_frame_end();chars_me_pipeline_close();
    /* Full queue and offline ME fall back without attempting a wait. */
    for(unsigned scenario=0;scenario<2;scenario++) {
        assert(chars_me_pipeline_open(128u*1024u));full=scenario==0;online=scenario==0;
        unsigned before=waits;pedestrian_frame();queue_ped(c,identities,4,1);chars_ped_me_kick();
        assert(!visual_write()->ped_ticket);chars_ped_me_submit();
        assert(calls==2 && waits==before && !delays);chars_frame_end();chars_me_pipeline_close();
    }
    full=0;online=1;
    test_crowd_limit(c);
    puts("pedestrian pipeline checks passed: identity ordering, private replay, arena reuse, bounded age, full/offline and 109/110/111-person crowds");
}
int main(void){synthetic();return 0;}
