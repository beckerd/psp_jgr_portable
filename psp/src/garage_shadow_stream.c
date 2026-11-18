#include "garage_shadow_stream.h"
#include "me_queue.h"
#include "shadow_buffer.h"
#include <pspkernel.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {PACKET_BYTES=128*1024,PACKET_COUNT=256};
typedef struct {unsigned vertices,indices,ni;} Mesh;
typedef struct __attribute__((aligned(64))) {
    unsigned count,used,failed;
    Mesh meshes[PACKET_COUNT] __attribute__((aligned(64)));
    unsigned char data[PACKET_BYTES] __attribute__((aligned(64)));
} Packets;
typedef struct __attribute__((aligned(64))) {
    GarageShadowStep step;
    void *job;
    Packets *packets;
} Work;
static Work work;
static struct {
    Packets *slots[2];
    const void *owner,*pending_owner;
    unsigned tag,frame,ticket,pending_frame,shown_frame;
    int front,back,discard,retiring,allocation_failed;
    float view[16],pending_view[16],shown_view[16];
    void (*release)(void *);
    void *asset;
} stream={.front=-1};

static void capture(void *context,const float (*v)[3],unsigned nv,const uint16_t *ix,unsigned ni)
{
    Packets *p=context;
    if(p->failed || !ni)return;
    if(p->count==PACKET_COUNT || nv>(PACKET_BYTES-p->used)/12){p->failed=1;return;}
    unsigned vertices=p->used,indices=vertices+nv*12;
    if(ni>(PACKET_BYTES-indices)/2){p->failed=1;return;}
    memcpy(p->data+vertices,v,nv*12);
    memcpy(p->data+indices,ix,ni*2);
    p->meshes[p->count++]=(Mesh){vertices,indices,ni};
    p->used=(indices+ni*2+3)&~3u;
}
static int run_chunk(int argument)
{
    (void)argument;Work *w=&work;
    int result=w->step(w->job,capture,w->packets);
    if(result<0)w->packets->failed=1;
    return result!=0 || w->packets->failed;
}
static void drop_buffers(void)
{
    for(unsigned i=0;i<2;i++){free(stream.slots[i]);stream.slots[i]=NULL;}
    stream.front=-1;
}
void garage_shadow_stream_poll(void)
{
    if(!stream.ticket)return;
    int status=me_shadow_poll(stream.ticket);
    if(status<0)return;
    stream.ticket=0;
    Packets *p=stream.slots[stream.back];
    if(status && !stream.discard) {
        sceKernelDcacheInvalidateRange(p,64);
        if(!p->failed && p->count<=PACKET_COUNT && p->used<=PACKET_BYTES) {
            if(p->count)sceKernelDcacheInvalidateRange(p->meshes,(p->count*sizeof(Mesh)+63)&~63u);
            if(p->used)sceKernelDcacheInvalidateRange(p->data,(p->used+63)&~63u);
            stream.front=stream.back;stream.shown_frame=stream.pending_frame;
            memcpy(stream.shown_view,stream.pending_view,sizeof stream.shown_view);
        }
    }
    stream.pending_owner=NULL;
    if(stream.retiring) {
        if(stream.release)stream.release(stream.asset);
        stream.release=NULL;stream.asset=NULL;stream.retiring=0;
        if(!stream.owner)drop_buffers();
    }
}
static int replay(const Packets *p,const float old[16],const float view[16])
{
    if(!p->count)return 0;
    /* Geometry is in the worker's PSP view space. GE uses today's camera
       multiplied by its inverse. Drop camera cuts where the old Z=1 volume
       trimming could expose an open shadow. Both cameras are rigid. */
    float relative[16]={0};relative[15]=1;
    for(unsigned r=0;r<3;r++) {
        const float *a=view+r*4;
        for(unsigned c=0;c<3;c++){
            const float *b=old+c*4;
            relative[r*4+c]=a[0]*b[0]+a[1]*b[1]+a[2]*b[2];
        }
        const float *row=relative+r*4;
        relative[r*4+3]=a[3]-(row[0]*old[3]+row[1]*old[7]+row[2]*old[11]);
    }
    float distance2=0;
    for(unsigned i=0;i<3;i++) {
        if(!(relative[i*5]>.98f))return 0;
        distance2+=relative[i*4+3]*relative[i*4+3];
    }
    if(!(distance2<12.f*12.f))return 0;
    const unsigned char *data=garage_shadow_publish(p->data,p->used);
    garage_shadow_begin();garage_shadow_view(relative);
    for(unsigned i=0;i<p->count;i++) {
        const Mesh *m=p->meshes+i;
        garage_shadow_draw_mesh((const void *)(data+m->vertices),(const void *)(data+m->indices),m->ni);
    }
    garage_shadow_end(view);
    return 1;
}
int garage_shadow_stream_frame(const void *owner,unsigned tag,const float view[16])
{
    garage_shadow_stream_poll();
    if(owner!=stream.owner || tag!=stream.tag) {
        if(stream.ticket){me_shadow_cancel(stream.ticket);stream.discard=1;}
        stream.front=-1;stream.owner=owner;stream.tag=tag;stream.allocation_failed=0;
    }
    stream.frame++;
    if(stream.front>=0 && stream.frame-stream.shown_frame<=4)
        replay(stream.slots[stream.front],stream.shown_view,view);
    if(stream.ticket || !me_shadow_available())return 0;
    stream.back=stream.front==0?1:0;
    if(stream.allocation_failed && !stream.slots[stream.back]) {
        if(stream.front<0)return 0;
        stream.back=stream.front;
    }
    memcpy(stream.view,view,sizeof stream.view);
    return 1;
}
int garage_shadow_stream_submit(void *job,unsigned bytes,GarageShadowStep step)
{
    Packets *p=stream.slots[stream.back];
    if(!stream.owner || stream.ticket || !step || !job || !bytes ||
       (((uintptr_t)job|bytes)&63))return 0;
    if(!p) {
        if(stream.allocation_failed)return 0;
        p=shadow_buffer_alloc(sizeof *p);
        if(p) {
            sceKernelDcacheWritebackInvalidateRange(p,sizeof *p);
            stream.slots[stream.back]=p;
        }else {
            stream.allocation_failed=1;
            if(stream.front<0)return 0;
            stream.back=stream.front;p=stream.slots[stream.back];
        }
    }
    /* Replay has already copied the complete frame to the GU. If only one
       buffer fits, the worker may safely overwrite it while fresh. */
    if(stream.front==stream.back)stream.front=-1;
    p->count=p->used=p->failed=0;sceKernelDcacheWritebackInvalidateRange(p,64);
    work.step=step;work.job=job;work.packets=p;
    sceKernelDcacheWritebackInvalidateRange(job,bytes);
    sceKernelDcacheWritebackRange(&work,sizeof work);
    stream.ticket=me_shadow_begin_published(run_chunk,0);
    if(!stream.ticket)return 0;
    stream.pending_owner=stream.owner;stream.pending_frame=stream.frame;stream.discard=0;
    memcpy(stream.pending_view,stream.view,sizeof stream.view);
    return 1;
}
int garage_shadow_stream_retire(const void *owner,void (*released)(void *),void *payload)
{
    if(stream.owner==owner){stream.owner=NULL;stream.front=-1;stream.allocation_failed=0;}
    if(stream.ticket && stream.pending_owner==owner && !stream.retiring) {
        me_shadow_cancel(stream.ticket);stream.discard=1;
        stream.release=released;stream.asset=payload;stream.retiring=1;return 1;
    }
    if(!stream.ticket && !stream.owner)drop_buffers();
    return 0;
}
