/* Deliberately stall the ME and retain GE reads across the next request. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define __PSP__ 1
static unsigned cache_prepares,cache_invalidates,cache_bytes,last_prepare,last_invalidate;
static void sceKernelDcacheWritebackInvalidateRange(void *p,unsigned bytes)
{assert(!((uintptr_t)p&63) && !(bytes&63));cache_prepares++;cache_bytes+=bytes;last_prepare=bytes;}
static void sceKernelDcacheInvalidateRange(void *p,unsigned bytes)
{assert(!((uintptr_t)p&63) && !(bytes&63));cache_invalidates++;last_invalidate=bytes;}
static void sceKernelDelayThread(unsigned us){(void)us;assert(0);}
static void sceGumUpdateMatrix(void){}
#include "../src/sky_me.c"
static int online=1,gameplay=1,fake_state,cancel_request;
static unsigned serial,fake_ticket,waits,draw_calls,published_begins;
static int (*worker)(int);
static const JgsVert *gpu_vertices;
static JgsVert gpu_copy[32];static unsigned gpu_count;
static void worker_step(void)
{
    if(fake_state!=1)return;
    if(cancel_request)fake_state=3;
    else if(worker(0))fake_state=2;
}
unsigned me_idle_begin(int (*chunk)(int),int arg)
{(void)chunk;(void)arg;assert(0);return 0;} /* Sky must not sweep the whole cache. */
unsigned me_idle_begin_published(int (*chunk)(int),int arg)
{
    assert(arg==0);
    if(!online || fake_state)return 0;
    published_begins++;
    worker=chunk;fake_state=1;cancel_request=0;return fake_ticket=++serial;
}
int me_idle_poll(unsigned id)
{
    if(id!=fake_ticket || !fake_state)return 0;
    if(fake_state==1)return -1;
    int complete=fake_state==2;fake_state=0;return complete;
}
void me_idle_cancel(unsigned id){if(id==fake_ticket && fake_state==1)cancel_request=1;}
int me_idle_wait(unsigned id)
{
    assert(!gameplay);waits++;me_idle_cancel(id);worker_step();return me_idle_poll(id);
}
void gfx_wait_idle(void){gpu_vertices=NULL;gpu_count=0;}
void ge_submit_model(const float *m){assert(m[0]==1 && m[5]==1 && m[10]==1);}
void ge_submit_draw(int primitive,int format,int count,const void *indices,const void *vertices)
{
    assert(primitive==GU_TRIANGLES && !indices && count<=32);
    assert(!gpu_vertices || gpu_vertices==vertices);(void)format;
    gpu_vertices=vertices;gpu_count=count;memcpy(gpu_copy,vertices,count*sizeof(JgsVert));draw_calls++;
}
int chars_bind_material_texture(Chars *c,unsigned texture){(void)c;(void)texture;return 1;}
/* Unused static GU test hook. All adapter draws use ge_submit_draw. */
static void sceGuDrawArray(int p,int f,int c,const void *i,const void *v)
{(void)p;(void)f;(void)c;(void)i;(void)v;assert(0);}
static void finish(void)
{
    unsigned chunks=0;
    while(fake_state==1) {
        worker_step();assert(++chunks<100);
        if(gpu_vertices)assert(!memcmp(gpu_vertices,gpu_copy,gpu_count*sizeof(JgsVert)));
    }
}
int main(void)
{
    JgcHeader h={.magic="JGC2",.n_chars=1,.n_bones=1,.n_batches=1,.n_verts=3,.n_idx=3};
    JgcChar model={.nbones=1};JgcBone bone={.parent=-1,.scl={1,1,1},.nbatch=1};
    JgcBatch batch={.n_vert=3,.n_idx=3,.flags=4};unsigned short indices[3]={0,1,2};
    struct {float u,v;unsigned colour;float x,y,z;unsigned short bone,pad;} vertices[3]={
        {.colour=~0u,.x=0,.y=0},{.colour=~0u,.x=1,.y=0},{.colour=~0u,.x=0,.y=1}};
    Chars c={.h=&h,.chars=&model,.bones=&bone,.batch=&batch,.verts=vertices,.idx=indices,.vert_stride=28};
    int models[3]={0};float roots[3][16]={{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    float planes[6][4]={{1,0,0,100},{-1,0,0,100},{0,1,0,100},{0,-1,0,100},{0,0,1,100},{0,0,-1,100}};
    sky_me_begin(&c,models,roots,1,planes);assert(ticket && cache_prepares==2);
    assert(!sky_me_draw(&c,models,roots,1,planes) && !waits && !draw_calls && !cache_invalidates);
    assert(cancel_request && fake_state==1);
    unsigned old=ticket;roots[0][3]=10;
    sky_me_begin(&c,models,roots,1,planes);assert(ticket==old && job.roots[0][3]==0);
    assert(!sky_me_draw(&c,models,roots,1,planes) && !waits);
    worker_step();sky_me_begin(&c,models,roots,1,planes);finish();
    assert(sky_me_draw(&c,models,roots,1,planes) && draw_calls==1 && !waits);
    assert(gpu_vertices[0].x==10);
    /* The preceding list can read its front buffer during the entire next
       ME request; CPU submission occurs after the normal display fence. */
    for(unsigned frame=0;frame<20;frame++) {
        const JgsVert *old_front=gpu_vertices;roots[0][3]=frame;
        unsigned before=cache_bytes;
        sky_me_begin(&c,models,roots,1,planes);assert(job.output!=old_front);
        if(frame)assert(last_prepare==SKY_ME_HEADER_BYTES && cache_bytes-before==SKY_ME_HEADER_BYTES);
        finish();assert(gpu_vertices==old_front);
        gfx_wait_idle();assert(sky_me_draw(&c,models,roots,1,planes));
        assert(last_invalidate==SKY_ME_HEADER_BYTES);
        assert(gpu_vertices!=old_front && gpu_vertices[0].x==frame && !waits);
    }
    assert(job_clean && output_clean[0] && output_clean[1]);
    /* Never draw even a completed result with mismatched camera state. */
    sky_me_begin(&c,models,roots,1,planes);finish();roots[0][3]+=1;
    assert(!sky_me_draw(&c,models,roots,1,planes));
    sky_me_begin(&c,models,roots,1,planes);finish();planes[0][3]+=1;
    assert(!sky_me_draw(&c,models,roots,1,planes));
    /* Late after partially generating an output is still a CPU fallback. */
    sky_me_begin(&c,models,roots,1,planes);
    for(unsigned i=0;i<4;i++)worker_step();
    assert(fake_state==1 && !sky_me_draw(&c,models,roots,1,planes));finish();
    online=0;sky_me_begin(&c,models,roots,1,planes);
    assert(!ticket && !sky_me_draw(&c,models,roots,1,planes));online=1;
    sky_me_begin(&c,models,roots,1,planes);finish();job.failed=1;
    assert(!sky_me_draw(&c,models,roots,1,planes) && !waits);
    sky_me_begin(&c,models,roots,1,planes);gameplay=0;sky_me_forget(&c);
    assert(waits==1 && !ticket && !owner && !gpu_vertices);
    assert(profile.late==2 && profile.busy==1 && profile.unavailable==1 && profile.overflow==1);
    assert(published_begins==profile.submitted);
    /* A fenced/re-published bank can reuse its descriptor address while
       changing storage aliases. Never retain old geometry through reload. */
    unsigned char replacement[sizeof vertices];memcpy(replacement,vertices,sizeof vertices);
    float replacement_x=7.f;unsigned replacement_color=0xff123456;
    memcpy(replacement+12,&replacement_x,4);memcpy(replacement+8,&replacement_color,4);
    unsigned short replacement_indices[3]={0,1,2};
    CharBatchGeometry page={replacement,replacement_indices};
    c.geometry=&page;c.verts=NULL;c.idx=NULL;gameplay=1;
    sky_me_begin(&c,models,roots,1,planes);finish();
    assert(sky_me_draw(&c,models,roots,1,planes));
    assert(gpu_vertices[0].x==roots[0][3]+replacement_x && gpu_vertices[0].color==replacement_color);
    gameplay=0;sky_me_forget(&c);assert(!owner && !gpu_vertices && waits==1);
    puts("sky nonblocking deadline/camera/buffer/teardown checks passed");return 0;
}
