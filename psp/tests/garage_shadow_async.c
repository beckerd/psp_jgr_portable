#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "garage_shadow_job.h"
#include "shadow_buffer.h"

/* The transport is manually advanced. Cache calls must never touch shared
   neighbouring cache lines. A pending ticket can outlive multiple owners. */
static void cache_lines(const void *p,unsigned bytes)
{assert(p && bytes && !(((uintptr_t)p|bytes)&63));}
#define sceKernelDcacheWritebackInvalidateRange cache_lines
#define sceKernelDcacheInvalidateRange cache_lines
#define sceKernelDcacheWritebackRange cache_lines
static unsigned attempts,deny_alloc;
static void *try_buffer(unsigned bytes)
{attempts++;return deny_alloc?NULL:shadow_buffer_alloc(bytes);}
#define shadow_buffer_alloc try_buffer
#include "garage_shadow_stream.c"
#undef shadow_buffer_alloc
static unsigned hw_ticket,available=1,drawn,copies,released;
static int hw_state,hw_cancel,(*worker)(int);
int me_shadow_available(void){return available;}
unsigned me_shadow_begin_published(int (*run)(int),int arg)
{assert(!arg);if(hw_state)return 0;worker=run;hw_state=1;hw_cancel=0;return ++hw_ticket;}
int me_shadow_poll(unsigned ticket)
{assert(ticket==hw_ticket);if(hw_state==1)return -1;int done=hw_state==2;hw_state=0;return done;}
void me_shadow_cancel(unsigned ticket){assert(ticket==hw_ticket);hw_cancel=1;}
static void tick(void){assert(hw_state==1);if(hw_cancel)hw_state=3;else if(worker(0))hw_state=2;}
void garage_shadow_begin(void){}
void garage_shadow_end(const float view[16]){(void)view;}
static float transform[16],marker;
void garage_shadow_view(const float m[16]){memcpy(transform,m,64);}
const unsigned char *garage_shadow_publish(const void *p,unsigned n){assert(n);copies++;return p;}
void garage_shadow_draw_mesh(const float (*v)[3],const uint16_t *ix,unsigned ni)
{assert(ni==3 && ix[0]==2 && v[ix[0]][0]==7);marker=v[1][1];drawn++;}
static const float ident[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
static int owner_a,owner_b;
typedef struct __attribute__((aligned(64))) {unsigned step,fail;float marker;} TestJob;
static int prepare(void *job,GarageShadowSubmit emit,void *context)
{
    TestJob *j=job;float v[3][3]={{3},{4},{7}};uint16_t ix[3]={2,1,0};
    v[1][1]=j->marker;
    if(j->fail){emit(context,v,PACKET_BYTES,ix,3);return 1;}
    emit(context,v,3,ix,3);return ++j->step==2;
}
static void release(void *p){assert(p==&owner_b);released++;}
static void check_low_memory(void)
{
    TestJob job={0};deny_alloc=1;unsigned before=attempts;
    assert(garage_shadow_stream_frame(&owner_a,1,ident,1));
    assert(!garage_shadow_stream_submit(&job,sizeof job,prepare));
    assert(!garage_shadow_stream_frame(&owner_a,1,ident,1));
    assert(attempts==before+1);
    deny_alloc=0;job.marker=1;
    assert(garage_shadow_stream_frame(&owner_a,2,ident,1));
    assert(garage_shadow_stream_submit(&job,sizeof job,prepare));tick();tick();
    deny_alloc=1;
    for(unsigned age=1;age<SHADOW_GARAGE_REFRESH_FRAMES;age++) {
        assert(!garage_shadow_stream_frame(&owner_a,2,ident,1));assert(marker==1);
    }
    assert(garage_shadow_stream_frame(&owner_a,2,ident,1));job.step=0;job.marker=2;
    assert(garage_shadow_stream_submit(&job,sizeof job,prepare));tick();
    assert(attempts==before+3 && !stream.slots[1]);
    /* The ME has written a mesh into the only slot. Both old meshes must
       still render on each late frame, from their separately owned bytes. */
    for(unsigned age=1;age<=SHADOW_GARAGE_REFRESH_FRAMES+1;age++) {
        unsigned n=drawn;assert(!garage_shadow_stream_frame(&owner_a,2,ident,1));
        assert(drawn==n+2 && marker==1 && !hw_cancel);
    }
    tick();
    unsigned completed=drawn;
    assert(garage_shadow_stream_frame(&owner_a,2,ident,1));
    assert(drawn==completed+2 && marker==2);job.step=0;job.fail=1;
    assert(garage_shadow_stream_submit(&job,sizeof job,prepare));tick();
    unsigned n=drawn;assert(!garage_shadow_stream_frame(&owner_a,2,ident,1));
    assert(drawn==n+2 && marker==2 && attempts==before+3);
    assert(!garage_shadow_stream_retire(&owner_a,NULL,NULL));
    assert(!stream.allocation_failed);deny_alloc=0;
}
static void check_stream(void)
{
    TestJob job={0};float view[16];memcpy(view,ident,sizeof view);
    assert(SHADOW_GARAGE_REFRESH_FRAMES==2 && SHADOW_JOB_TIMEOUT_FRAMES==10 && SHADOW_MAX_AGE==20);
    stream.frame=UINT32_MAX-4;
    available=0;assert(!garage_shadow_stream_frame(&owner_a,1,view,1));available=1;
    assert(garage_shadow_stream_frame(&owner_a,1,view,1));
    assert(garage_shadow_stream_submit(&job,sizeof job,prepare));tick();
    assert(!garage_shadow_stream_frame(&owner_a,1,view,1));assert(!drawn);
    tick();
    /* Refresh on frame two. A continuous pan is valid through both the
       job's ten-frame deadline and the previous pose's longer display age. */
    view[3]=4.f;
    assert(garage_shadow_stream_frame(&owner_a,1,view,1));
    assert(copies==1 && drawn==2 && transform[3]==view[3]);
    job.step=0;assert(garage_shadow_stream_submit(&job,sizeof job,prepare));tick();
    unsigned pending=hw_ticket;
    for(unsigned age=SHADOW_GARAGE_REFRESH_FRAMES+1;age<=SHADOW_MAX_AGE;age++) {
        unsigned n=drawn;view[3]+=2;
        int visible=(age%3)!=0;
        assert(!garage_shadow_stream_frame(&owner_a,1,view,visible));
        assert(drawn==n+2*visible && (!visible || transform[3]==view[3]) && hw_ticket==pending);
        assert(hw_cancel==(age-SHADOW_GARAGE_REFRESH_FRAMES>SHADOW_JOB_TIMEOUT_FRAMES));
    }
    unsigned before=drawn;
    assert(!garage_shadow_stream_frame(&owner_a,1,view,1));assert(drawn==before && hw_cancel);
    tick();garage_shadow_stream_poll();
    /* Rebuild immediately after the overdue job retires; on a camera cut
       even a one-frame-old result cannot reappear or throttle the next shot. */
    assert(garage_shadow_stream_frame(&owner_a,1,view,1));
    job.step=0;assert(garage_shadow_stream_submit(&job,sizeof job,prepare));tick();tick();
    assert(!garage_shadow_stream_frame(&owner_a,1,view,1));assert(drawn==before+2);
    view[3]+=50;assert(garage_shadow_stream_frame(&owner_a,1,view,1));assert(drawn==before+2);
    job.step=0;assert(garage_shadow_stream_submit(&job,sizeof job,prepare));tick();
    view[3]-=50;assert(!garage_shadow_stream_frame(&owner_a,1,view,1));assert(drawn==before+2 && hw_cancel);
    tick();assert(garage_shadow_stream_frame(&owner_a,1,view,1));assert(drawn==before+2);
    before=drawn;
    job.step=0;assert(garage_shadow_stream_submit(&job,sizeof job,prepare));tick();
    assert(!garage_shadow_stream_frame(&owner_b,2,view,1));assert(hw_cancel);
    assert(garage_shadow_stream_retire(&owner_a,release,&owner_b));
    assert(!garage_shadow_stream_retire(&owner_a,release,&owner_b));garage_shadow_stream_poll();
    assert(!released);tick();garage_shadow_stream_poll();assert(released==1);
    assert(garage_shadow_stream_frame(&owner_b,2,view,1));job.fail=1;
    assert(garage_shadow_stream_submit(&job,sizeof job,prepare));tick();
    assert(!garage_shadow_stream_frame(&owner_b,2,view,1));assert(drawn==before);
    assert(!garage_shadow_stream_retire(&owner_b,NULL,NULL));assert(!stream.slots[0]&&!stream.slots[1]);
}

/* The legacy sync renderer uses the same host scalar hierarchy as the PSP
   VFPU adapter. Compare all resident/motion combinations against the worker. */
void chars_pose_mesh_matrices(const Chars *c,const JgcChar *ch,const CharPose *pose,
                              const float root[16],float mats[64][16])
{
    for(unsigned i=0;i<ch->nbones;i++){
        float local[16];chars_local_matrix(local,pose[i].ev,pose[i].pos,pose[i].ang,pose[i].scl);
        int parent=c->bones[ch->bone0+i].parent;
        chars_affine_multiply(mats[i],parent<0?root:mats[parent-ch->bone0],local);
    }
}
typedef struct {uint64_t hash;unsigned meshes;} Digest;
static void mesh(void *out,const float (*v)[3],unsigned nv,const uint16_t *ix,unsigned ni)
{
    Digest *d=out;d->meshes++;
    for(unsigned i=0;i<ni;i++) {
        assert(ix[i]<nv);const unsigned char *p=(const void *)v[ix[i]];
        for(unsigned j=0;j<12;j++)d->hash=(d->hash^p[j])*UINT64_C(1099511628211);
    }
}
static void check_banks(const char *cast_path,const char *shadow_path)
{
    FILE *f=fopen(cast_path,"rb");assert(f);assert(!fseek(f,0,SEEK_END));long bytes=ftell(f);
    rewind(f);Chars bank={0};bank.base=malloc(bytes);assert(fread(bank.base,1,bytes,f)==(size_t)bytes);fclose(f);
    bank.h=(void *)bank.base;bank.chars=(void *)(bank.base+bank.h->off_chars);
    bank.bones=(void *)(bank.base+bank.h->off_bones);bank.motions=(void *)(bank.base+bank.h->off_motions);
    GarageShadow s;assert(!garage_shadow_load(&s,shadow_path));
    for(unsigned mode=0;mode<2;mode++)for(unsigned k=0;k<3;k++) {
        garage_shadow_exact(mode);GarageShadowJob j={0};float view[16],root[16];
        memcpy(view,ident,64);view[11]=-75;memcpy(root,ident,64);
        float planes[6][4]={{0,0,-1,5},{0,0,1,100},{-1,0,0,10},{1,0,0,10},{0,1,0,10},{0,-1,0,10}};
        garage_shadow_frustum(k==1?planes:NULL);garage_shadow_job_start(&j,&s,&bank,view);
        Digest expected={0},actual={0};
        for(unsigned i=0;i<15;i++)if(s.residents[i][1]) {
            float frame=i*3.f+.375f;int angle=937*i;
            float yaw=angle*(6.283185307f/65536.f);
            root[0]=root[10]=cosf(yaw);root[2]=sinf(yaw);root[8]=-root[2];root[3]=i;root[7]=-5;root[11]=-15;
            assert(garage_shadow_resident(&s,&bank,i,k,frame,root,view,mesh,&expected)>=0);
            j.actors[j.count++]=(GarageShadowActor){i,k,frame,root[3],root[7],root[11],angle};
        }
        unsigned calls=0;int done;
        do {unsigned n=actual.meshes;done=garage_shadow_job_step(&j,mesh,&actual);assert(done>=0 && actual.meshes<=n+1);calls++;}while(!done);
        assert(calls==s.header->nodes && expected.meshes && expected.meshes==actual.meshes && expected.hash==actual.hash);
    }
    garage_shadow_free(&s);free(bank.base);
}
int main(int argc,char **argv)
{
    check_stream();check_low_memory();if(argc==3)check_banks(argv[1],argv[2]);puts("garage shadow checks passed");
}
