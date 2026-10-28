#define JGR_TEST_VISUAL_PIPELINE 1
#define JGR_TEST_ACTOR_TRANSPORT 1
#include <assert.h>
#include <stdint.h>
static unsigned allocation_limit=160u*1024u;
#define JGR_CHAR_ALLOC_LIMIT allocation_limit
static unsigned polls,waits,delays,cancels;
static int online=1,full;
static void sceKernelDcacheWritebackRange(const void *p,unsigned n){assert(!((uintptr_t)p&63) && !(n&63));}
static void sceKernelDcacheWritebackInvalidateRange(void *p,unsigned n){assert(!((uintptr_t)p&63) && !(n&63));}
static void sceKernelDcacheInvalidateRange(void *p,unsigned n){assert(!((uintptr_t)p&63) && !(n&63));}
static void sceKernelDelayThread(unsigned n){(void)n;delays++;}
#define main actor_reference_main
#include "actor_render.c"
#undef main
static unsigned sequence,status[256],cancelled[256];
int me_available(void){return online;}
unsigned me_queue_begin(int (*fn)(int),int arg)
{(void)fn;(void)arg;if(!online || full)return 0;assert(sequence<255);status[++sequence]=1;return sequence;}
unsigned me_queue_begin_visual(int (*fn)(int),int arg){return me_queue_begin(fn,arg);}
int me_queue_poll(unsigned ticket,unsigned *a,unsigned *b,unsigned *c)
{assert(ticket && ticket<=sequence);*a=*b=*c=0;polls++;return status[ticket]==1 ? -1:status[ticket]==2;}
void me_queue_cancel(unsigned ticket){assert(ticket && ticket<=sequence);cancelled[ticket]=1;cancels++;}
int me_queue_wait(unsigned ticket,unsigned *a,unsigned *b,unsigned *c)
{waits++;status[ticket]=3;return me_queue_poll(ticket,a,b,c);}
static void complete(MeVisualSlot *s)
{while(!actor_render_step(&s->actor)){}status[s->actor_ticket]=2;}
int main(void)
{
    unsigned char pixels[2048]={0};float radius=4,root[16];m_ident(root);
    JgcHeader h={.magic="JGC2",.n_chars=1,.n_bones=1,.n_batches=1,.n_verts=3,.n_idx=3,.n_tex=1};
    JgcChar model={.nbones=1};JgcTex texture={.w=32,.h=16,.off_pix=1024};
    JgcBone bone={.parent=-1,.scl={1,1,1},.nbatch=1};JgcBatch batch={.n_vert=3,.n_idx=3};
    SkinVert vertices[3]={0};unsigned short indices[3]={0,1,2};
    vertices[0].x=1;vertices[1].y=1;vertices[2].z=1;
    Chars c={.h=&h,.chars=&model,.bones=&bone,.batch=&batch,.tex=&texture,.base=pixels,
        .verts=(void *)vertices,.idx=indices,.vert_stride=28,.render_radius=&radius};
    assert(chars_me_pipeline_open(256u*1024u));
    chars_frame_begin();record_reset();assert(chars_actor_me_prepare(&c,&c,0,root,0,0));chars_actor_me_kick();
    MeVisualSlot *first=visual_write();unsigned first_ticket=first->actor_ticket;
    assert(first_ticket && !chars_actor_me_draw(&c,&c,0,root,0,0));
    chars_draw_one_xf(&c,0,root,0,0);uint64_t reference_hash=draw_hash;
    chars_actor_me_finish();chars_frame_end();assert(!waits && !delays && !cancelled[first_ticket]);
    complete(first);
    chars_frame_begin();record_reset();root[3]=1;
    assert(chars_actor_me_prepare(&c,&c,0,root,0,1));chars_actor_me_kick();MeVisualSlot *second=visual_write();
    assert(second!=first && second->actor_ticket);
    assert(chars_actor_me_draw(&c,&c,0,root,0,1));assert(draw_hash==reference_hash);
    for(unsigned p=0;p<GE_PACKET_PAGES;p++)if(first->pins[p])assert(ge_packet_pinned[p]);
    /* One frame of work may still run while CPU/GE consume the previous one. */
    chars_actor_me_finish();chars_frame_end();assert(!waits && !delays);
    unsigned pending=second->actor_ticket;ActorMeEntry immutable=second->actor.entry[0];
    chars_frame_begin();record_reset();root[3]=2;
    assert(!chars_actor_me_draw(&c,&c,0,root,0,2));
    assert(chars_actor_me_prepare(&c,&c,0,root,0,2));chars_actor_me_kick();
    assert(!memcmp(&immutable,second->actor.entry,sizeof immutable));
    assert(visual_write()!=second && !waits && !delays);
    chars_frame_end();chars_frame_begin();record_reset();
    assert(cancelled[pending] && second->actor_ticket==pending); /* cancellation is not retirement */
    assert(!chars_actor_me_draw(&c,&c,0,root,0,3));
    status[pending]=3;visual_poll(second);assert(!second->actor_ticket);
    /* A model/motion change or teleport never consumes the previous pose. */
    MeVisualSlot *other=me_visual.slot[0]==second ? me_visual.slot[1]:me_visual.slot[0];
    if(other->actor_ticket)complete(other);
    root[3]=1000;assert(!chars_actor_me_draw(&c,&c,0,root,0,3));
    assert(!waits && !delays);
    chars_frame_end();chars_me_pipeline_close();assert(!me_visual.active && !me_visual.allocation);
    /* No optional memory means current CPU rendering, no job or blocking. */
    assert(!chars_me_pipeline_open(0));chars_frame_begin();record_reset();
    assert(!chars_actor_me_prepare(&c,&c,0,root,0,0));chars_frame_end();chars_me_pipeline_close();
    /* Fragmented heap: retain useful paired slots below the requested size.
       No per-frame allocation retry; the ordinary queue still draws them. */
    char_limit_active=1;
    unsigned bytes=chars_me_pipeline_open(384u*1024u);
    assert(bytes && bytes<=allocation_limit);
    chars_frame_begin();record_reset();
    assert(chars_actor_me_prepare(&c,&c,0,root,0,0));chars_actor_me_kick();
    complete(visual_write());chars_frame_end();chars_frame_begin();record_reset();
    assert(chars_actor_me_draw(&c,&c,0,root,0,0));chars_frame_end();chars_me_pipeline_close();
    /* Total allocation failure retains CPU rendering and no stale slots. */
    allocation_limit=0;
    assert(!chars_me_pipeline_open(384u*1024u));
    assert(!me_visual.slot[0] && !me_visual.slot[1] && !me_visual.allocation);
    unsigned previous_sequence=sequence;
    chars_frame_begin();record_reset();
    assert(!chars_actor_me_prepare(&c,&c,0,root,0,0));
    assert(sequence==previous_sequence);chars_frame_end();chars_me_pipeline_close();
    char_limit_active=0;
    forget_packets(&c);
    printf("visual pipeline checks passed: frame latency, pinned inputs, late/cancel ownership, no frame-path waits (%u polls)\n",polls);
}
