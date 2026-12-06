/* The strip runs of an actor packet (char_packet_runs) on made-up triangle
   lists: what the commands draw is the list's own triangles, in the list's
   order and with each triangle's winding, for fewer indices; a list with no
   run of three triangles, or one that does not fit, is refused whole. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "ge_list.h"
static unsigned char ge_packet_pinned[4];static unsigned short ge_packet_owner[4]; /* the include's page table, unused here */
#include "char_ped_packets.inc"

static unsigned state=5;
static unsigned any(unsigned below){state=state*1664525u+1013904223u;return (state>>10)%below;}

/* What the GE draws for the commands: a strip's odd triangles have their
   first two corners exchanged, so every triangle keeps its winding. */
static unsigned drawn(unsigned short *out,const unsigned char *packed,unsigned width,unsigned used)
{
    const GeIndexRuns *runs=(const void *)(packed+((used*width+3u)&~3u));
    unsigned at=0,n=0;
    assert(runs->primitives[runs->count]==0x0b000000u);
    for(unsigned c=0;c<runs->count;c++) {
        unsigned command=runs->primitives[c],count=command&0xffffu,kind=command>>16;
        unsigned short v[CHAR_STRIP_MAX_INDICES];
        assert(count>=3 && at+count<=used);
        for(unsigned i=0;i<count;i++)v[i]=width==1 ? packed[at+i]:((const unsigned short *)(const void *)packed)[at+i];
        if(kind==0x0403u) {
            assert(count%3==0);
            memcpy(out+n,v,count*2u);n+=count;
        } else {
            assert(kind==0x0404u && count>=5); /* a run is three triangles or more */
            for(unsigned k=0;k+2<count;k++) {
                out[n++]=k&1 ? v[k+1]:v[k];out[n++]=k&1 ? v[k]:v[k+1];out[n++]=v[k+2];
            }
        }
        at+=count;
    }
    assert(at==used);
    return n;
}
/* A list as a model holds it: runs of strip order between loose triangles. */
static unsigned made_up(unsigned short *idx,unsigned vertices,unsigned most)
{
    unsigned n=0;
    while(n+3<=most) {
        unsigned run=any(3) ? 1+any(9):1,a=any(vertices),b=any(vertices),c;
        while(b==a)b=any(vertices);
        for(unsigned k=0;k<run && n+3<=most;k++) {
            do c=any(vertices);while(c==a || c==b);
            idx[n++]=k&1 ? b:a;idx[n++]=k&1 ? a:b;idx[n++]=c;
            a=b;b=c;
        }
    }
    return n;
}
int main(void)
{
    static unsigned short idx[CHAR_STRIP_MAX_INDICES],back[CHAR_STRIP_MAX_INDICES+8];
    static union {unsigned char bytes[CHAR_STRIP_MAX_INDICES*2+64];unsigned align;} packet;
    unsigned saved=0,total=0,refused=0;
    for(unsigned round=0;round<400;round++) {
        unsigned vertices=round&1 ? 12+any(244):300+any(900),width=vertices<=256 ? 1u:2u;
        unsigned count=made_up(idx,vertices,6+3*any(CHAR_STRIP_MAX_INDICES/3-1)),used=count;
        unsigned capacity=count*2u; /* the room an actor packet has: its own 16-bit list */
        memset(&packet,0xa5,sizeof packet);
        unsigned bytes=char_packet_runs(packet.bytes,idx,count,width,capacity,&used);
        if(!bytes){refused++;assert(used==count);continue;}
        assert(used<count && bytes<=capacity && bytes==((used*width+3u)&~3u)+4u*(4u+((const GeIndexRuns *)(const void *)(packet.bytes+((used*width+3u)&~3u)))->count));
        assert(packet.bytes[bytes]==0xa5); /* nothing past what it reports */
        assert(drawn(back,packet.bytes,width,used)==count && !memcmp(back,idx,count*2u));
        saved+=count-used;total+=count;
    }
    assert(total && saved*5u>total && refused<400);
    /* Loose triangles only: nothing to gain, the list stays as it is. */
    unsigned short loose[12]={0,1,2, 5,4,3, 6,7,8, 2,9,1};unsigned used=12;
    assert(!char_packet_runs(packet.bytes,loose,12,1,24,&used) && used==12);
    /* One run of three triangles: five indices where the list has nine. */
    unsigned short run[9]={0,1,2, 2,1,3, 2,3,4};used=9;
    unsigned bytes=char_packet_runs(packet.bytes,run,9,1,64,&used);
    assert(bytes==8u+4u*5u && used==5 && drawn(back,packet.bytes,1,used)==9 && !memcmp(back,run,18));
    /* The commands need room as well: the same run is refused where they do
       not fit, as in a packet of its own nine 16-bit indices; so is a list
       longer than the encoder's table. */
    used=9;assert(!char_packet_runs(packet.bytes,run,9,1,bytes-1u,&used) && used==9);
    used=9;assert(!char_packet_runs(packet.bytes,run,9,1,18,&used) && used==9);
    used=CHAR_STRIP_MAX_INDICES+3;assert(!char_packet_runs(packet.bytes,idx,CHAR_STRIP_MAX_INDICES+3,2,sizeof packet.bytes,&used));
    printf("actor strips: ok (%u of %u indices saved on made-up lists)\n",saved,total);
    return 0;
}
