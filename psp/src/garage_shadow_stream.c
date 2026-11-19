#include "garage_shadow_stream.h"
#include "garage_render_list.h"
#include "shadow_cadence.h"
#include "me_queue.h"
#include "shadow_buffer.h"
#include <pspkernel.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {PACKET_BYTES=128*1024,PACKET_COUNT=256};
typedef struct {unsigned vertices,indices,ni;} Mesh;
typedef struct {
    const Mesh *meshes;
    const unsigned char *data;
    unsigned count,used,clipped;
} Display;
typedef struct __attribute__((aligned(64))) {
    unsigned count,used,failed,clipped,mesh_limit,data_limit;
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
    Display shown;
    const void *owner,*pending_owner;
    unsigned tag,frame,ticket,pending_frame,shown_frame;
    int front,back,discard,retiring,allocation_failed,scheduled;
    float view[16],pending_view[16],shown_view[16];
    void (*release)(void *);
    void *asset;
} stream={.front=-1};

static void capture(void *context,const float (*v)[3],unsigned nv,const uint16_t *ix,unsigned ni)
{
    Packets *p=context;
    if(p->failed || !ni)return;
    if(p->count==p->mesh_limit || nv>(p->data_limit-p->used)/12){p->failed=1;return;}
    unsigned vertices=p->used,indices=vertices+nv*12;
    if(ni>(p->data_limit-indices)/2){p->failed=1;return;}
    /* source_shadow_prepare moves cut endpoints to exactly Z=1, which is
       -1 after conversion to PSP view space. Uncut volumes reproject freely. */
    if(!p->clipped)for(unsigned i=0;i<nv;i++)if(v[i][2]==-1.f){p->clipped=1;break;}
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
            stream.shown=(Display){p->meshes,p->data,p->count,p->used,p->clipped};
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
static int relative_view(float relative[16],const float old[16],const float view[16])
{
    /* Geometry is in the worker's PSP view space. GE uses today's camera
       multiplied by its inverse. Drop camera cuts where the old Z=1 volume
       trimming could expose an open shadow. Both cameras are rigid. */
    relative[12]=relative[13]=relative[14]=0.f;relative[15]=1.f;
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
    return distance2<12.f*12.f;
}
static void replay(const Display *p,const float relative[16],const float view[16])
{
    if(!p->count)return;
#ifdef __PSP__
    if(gfx_room_list_active)gfx_room_reserve(p->used+p->count*128u+4096u);
#endif
    const unsigned char *data=garage_shadow_publish(p->data,p->used);
    garage_shadow_begin();garage_shadow_view(relative);
    for(unsigned i=0;i<p->count;i++) {
        const Mesh *m=p->meshes+i;
        garage_shadow_draw_mesh((const void *)(data+m->vertices),(const void *)(data+m->indices),m->ni);
    }
    garage_shadow_end(view);
}
int garage_shadow_stream_frame(const void *owner,unsigned tag,const float view[16],int visible)
{
    stream.frame++;
    garage_shadow_stream_poll();
    float relative[16];
    int changed=owner!=stream.owner || tag!=stream.tag;
    /* Compare consecutive displayed cameras for cuts. Smooth camera travel
       over a held pose may span much farther than one frame's cut threshold. */
    if(changed || !relative_view(relative,stream.view,view)) {
        if(stream.ticket && !stream.discard){me_shadow_cancel(stream.ticket);stream.discard=1;}
        stream.front=-1;stream.scheduled=0;
        if(changed)stream.allocation_failed=0;
        stream.owner=owner;stream.tag=tag;
    }
    memcpy(stream.view,view,sizeof stream.view);
    if(stream.front>=0) {
        int near=relative_view(relative,stream.shown_view,view);
        if(stream.frame-stream.shown_frame<=SHADOW_MAX_AGE && (near || !stream.shown.clipped)) {
            if(visible)replay(&stream.shown,relative,view);
        }else {
            stream.front=-1;
            if(!stream.ticket)stream.scheduled=0;
        }
    }
    if(stream.ticket && !stream.discard && stream.frame-stream.pending_frame>SHADOW_JOB_TIMEOUT_FRAMES) {
        me_shadow_cancel(stream.ticket);stream.discard=1;
    }
    if(stream.ticket || (stream.scheduled && stream.frame-stream.pending_frame<SHADOW_GARAGE_REFRESH_FRAMES) ||
       !me_shadow_available())return 0;
    stream.back=stream.front==0?1:0;
    if(stream.allocation_failed && !stream.slots[stream.back]) {
        if(stream.front<0)return 0;
        stream.back=stream.front;
    }
    return 1;
}
static unsigned aligned_bytes(unsigned n){return (n+63u)&~63u;}
/* If only one full buffer fits, preserve the completed mesh ranges at its
   tail. The ME may fill only the disjoint head while the CPU replays this
   capture. Both boundaries are cache-line aligned. */
static void reserve_display(Packets *p)
{
    /* Sixteen 12-byte records cover three complete cache lines. Start
       the tail at an actual array element as well as a cache boundary. */
    unsigned mesh_limit=PACKET_COUNT-((stream.shown.count+15u)&~15u);
    unsigned mesh_bytes=(PACKET_COUNT-mesh_limit)*sizeof(Mesh);
    unsigned data_bytes=aligned_bytes(stream.shown.used);
    unsigned data_offset=sizeof p->data-data_bytes;
    Mesh *meshes=p->meshes+mesh_limit;
    unsigned char *data=p->data+data_offset;
    if(mesh_bytes && stream.shown.meshes!=meshes) {
        memmove(meshes,stream.shown.meshes,stream.shown.count*sizeof *meshes);
        sceKernelDcacheWritebackRange(meshes,mesh_bytes);
    }
    if(data_bytes && stream.shown.data!=data) {
        memmove(data,stream.shown.data,stream.shown.used);
        sceKernelDcacheWritebackRange(data,data_bytes);
    }
    stream.shown.meshes=meshes;stream.shown.data=data;
    p->mesh_limit=mesh_limit;p->data_limit=data_offset;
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
    p->mesh_limit=PACKET_COUNT;p->data_limit=PACKET_BYTES;
    if(stream.front==stream.back)reserve_display(p);
    p->count=p->used=p->failed=p->clipped=0;sceKernelDcacheWritebackInvalidateRange(p,64);
    work.step=step;work.job=job;work.packets=p;
    sceKernelDcacheWritebackInvalidateRange(job,bytes);
    sceKernelDcacheWritebackRange(&work,sizeof work);
    stream.ticket=me_shadow_begin_published(run_chunk,0);
    if(!stream.ticket)return 0;
    stream.pending_owner=stream.owner;stream.pending_frame=stream.frame;stream.discard=0;stream.scheduled=1;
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
