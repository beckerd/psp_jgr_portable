/* The packet pool's choice of pages: a run nobody has drawn from for a while
   before a run in recent use, the pins of the frame left alone, and the ring
   rule alone once nothing idle is left. Made-up packets; no bank is read. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#define CHAR_GE_SKINNING 1
static void sceKernelDcacheWritebackAll(void){}
static void sceKernelDcacheWritebackRange(const void *p,unsigned n){(void)p;(void)n;}
#include "charanim.c"
static void sceGuDrawArray(int p,int f,int n,const void *i,const void *v){(void)p;(void)f;(void)n;(void)i;(void)v;}

enum { EACH=16,PACKETS=GE_PACKET_PAGES/EACH };
static Chars bank; /* stands for any open bank */
static unsigned taken;
/* What a caller of packet_memory does with its table entry. */
static GePacket *take(unsigned wanted)
{
    assert(taken<512);
    GePacket *slot=ge_packets+taken;unsigned page=0,pages=0;
    unsigned char *memory=packet_memory(wanted*256u,&page,&pages,slot);
    if(!memory)return NULL;
    assert(pages==wanted && memory==ge_packet_memory+page*256u);
    for(unsigned i=0;i<pages;i++)assert(ge_packet_pinned[page+i]);
    *slot=(GePacket){.bank=&bank,.vertices=memory,.page=(unsigned short)page,.pages=(unsigned short)pages};
    taken++;return slot;
}
static void draw(const GePacket *p){assert(p->bank);memset(ge_packet_pinned+p->page,1,p->pages);}
/* chars_frame_begin's two lines for the pool. */
static void frame(void){packet_pages_frame();memset(ge_packet_pinned,0,sizeof ge_packet_pinned);}
static unsigned live(void){unsigned n=0;for(unsigned i=0;i<512;i++)n+=ge_packets[i].bank!=NULL;return n;}
static void fill(void)
{
    memset(ge_packets,0,sizeof ge_packets);memset(ge_packet_pinned,0,sizeof ge_packet_pinned);
    memset(ge_packet_owner,0,sizeof ge_packet_owner);memset(ge_packet_used,0,sizeof ge_packet_used);
    ge_packet_cursor=0;packet_frame=0;taken=0;ge_packets_active=1;
    for(unsigned i=0;i<PACKETS;i++){GePacket *p=take(EACH);assert(p==ge_packets+i && p->page==i*EACH);}
    assert(!take(1)); /* every page belongs to this frame */
    assert(!ge_packet_cursor && live()==PACKETS);
    frame();
}
/* frames with every packet drawn but those the rule names */
static void frames(unsigned count,int (*resting)(unsigned packet,unsigned at))
{
    for(unsigned f=0;f<count;f++) {
        for(unsigned i=0;i<PACKETS;i++)if(!resting || !resting(i,f))draw(ge_packets+i);
        frame();
    }
}
static int rest_40_to_44(unsigned i,unsigned f){(void)f;return i>=40 && i<=44;}
static int rest_in_turn(unsigned i,unsigned f){return i==10 || (i==20 && f>=150) || (i==30 && f>=195);}
static int rest_50(unsigned i,unsigned f){(void)f;return i==50;}

static void idle_before_recent(void)
{
    fill();frames(700,rest_40_to_44);
    /* The builder comes first in its frame: nothing is pinned, and the ring
       rule alone would take packet 0, drawn one frame ago. */
    GePacket *a=take(EACH);
    assert(a && a->page==40*EACH && !ge_packets[40].bank && ge_packets[0].bank && live()==PACKETS);
    GePacket *b=take(3*EACH);
    assert(b && b->page==41*EACH && !ge_packets[41].bank && !ge_packets[42].bank && !ge_packets[43].bank);
    /* One idle packet is left and two are wanted: every step refuses, and
       the ring rule takes the run at the cursor. */
    assert(ge_packet_cursor==44*EACH);
    GePacket *c=take(2*EACH);
    assert(c && c->page==44*EACH && !ge_packets[44].bank && !ge_packets[45].bank);
    for(unsigned s=0;s<3;s++)assert(packet_idle_refused[s]==2*EACH);
    /* A longer run is not asked of the steps again in this frame. */
    GePacket *d=take(2*EACH+8);
    assert(d && d->page==46*EACH);
    for(unsigned s=0;s<3;s++)assert(packet_idle_refused[s]==2*EACH);
    frame();
    for(unsigned s=0;s<3;s++)assert(packet_idle_refused[s]==0xffff);
}
static void steps(void)
{
    fill();frames(200,rest_in_turn);
    /* Idle for 200, 50 and 5 frames: the one past the 120 frames goes first. */
    GePacket *a=take(EACH);
    assert(a && a->page==10*EACH && !ge_packets[10].bank && ge_packets[20].bank && ge_packets[30].bank);
    frame();
    GePacket *b=take(EACH);
    assert(b && b->page==20*EACH && !ge_packets[20].bank && ge_packets[30].bank);
    frame();
    /* Five frames are within the last step: the ring rule, from the cursor. */
    assert(ge_packet_cursor==21*EACH);
    GePacket *c=take(EACH);
    assert(c && c->page==21*EACH && !ge_packets[21].bank && ge_packets[30].bank);
}
static void pins(void)
{
    fill();frames(700,rest_50);
    /* Drawn in this frame before the builder comes: no step may take it. */
    draw(ge_packets+50);
    GePacket *a=take(EACH);
    assert(a && a->page==0 && ge_packets[50].bank && !ge_packets[0].bank);
    for(unsigned i=1;i<PACKETS;i++)draw(ge_packets+i);
    unsigned before=live();
    assert(!take(1) && live()==before);
}
static void gone_packets_are_free(void)
{
    fill();frames(3,NULL);
    /* A closed bank: its pages were drawn from a frame ago and are nobody's. */
    ge_packets[7].bank=NULL;
    GePacket *a=take(EACH);
    assert(a && a->page==7*EACH && live()==PACKETS);
    /* Free pages at the cursor are taken there, as the tinted copies expect. */
    assert(ge_packet_cursor==8*EACH);
    ge_packets[8].bank=NULL;
    GePacket *b=take(EACH);
    assert(b && b->page==8*EACH && live()==PACKETS);
}
static void marks(void)
{
    memset(ge_packets,0,sizeof ge_packets);memset(ge_packet_pinned,0,sizeof ge_packet_pinned);
    memset(ge_packet_owner,0,sizeof ge_packet_owner);memset(ge_packet_used,0,sizeof ge_packet_used);
    ge_packet_cursor=0;packet_frame=0;taken=0;ge_packets_active=1;
    GePacket *a=take(3),*b=take(5),*c=take(7);
    assert(a && b && c && b->page==3 && c->page==8);
    frame();
    unsigned built=packet_frame;
    draw(b);frame();
    assert(packet_frame==built+1);
    for(unsigned i=0;i<15;i++)assert(ge_packet_used[i]==(i>=3 && i<8 ? packet_frame:built));
    for(unsigned i=15;i<GE_PACKET_PAGES;i++)assert(!ge_packet_used[i]);
    draw(a);draw(c);frame();
    for(unsigned i=0;i<15;i++)assert(ge_packet_used[i]==(i>=3 && i<8 ? packet_frame-1:packet_frame));
}
int main(void)
{
    assert(GE_PACKET_PAGES%EACH==0 && PACKETS<=512);
    idle_before_recent();steps();pins();gone_packets_are_free();marks();
    puts("packet pool: ok");
    return 0;
}
