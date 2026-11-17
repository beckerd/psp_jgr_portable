#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
static unsigned skipped,alloc_fail;
static void *optional_alloc(size_t bytes){return alloc_fail?NULL:malloc(bytes);}
#define COL_SUBPATCH_ALLOC optional_alloc
#define COL_SUBPATCH_SKIPPED(n) (skipped+=(n))
#include "../src/collide.c"

static unsigned seed=0x2ca047u,checks;
static unsigned random32(void){seed=seed*1664525u+1013904223u;return seed;}
static float jitter(float scale){return ((int)(random32()&65535)-32768)*(scale/32768.f);}
typedef struct {unsigned hash,count;const Collision *world;int nested;} Filter;
static int accept_ordered(const ColTri *tri,const float *normal,const void *context)
{
    Filter *f=(Filter *)context;unsigned bits;
    for(unsigned i=0;i<9;i++){memcpy(&bits,tri->v+i,4);f->hash=(f->hash^bits)*16777619u;}
    f->hash=(f->hash^tri->surf)*16777619u;f->count++;
    if(f->nested && f->count==1) {
        const float a[3]={-34,50,128},b[3]={-34,-20,128};ColHit hit;
        (void)col_probe(f->world,a,b,99,&hit);
    }
    return tri->surf%3!=1 && normal[1]>-.8f;
}
static unsigned long long ray_before,ray_after,body_before,body_after;
static void query(Collision *c,ColSubpatches *prepared,const float a[3],const float b[3],unsigned mask,unsigned kind,int nested)
{
    ColHit hit[2];ColBodyHit body[2][32];Filter filters[2];int result[2];unsigned work[2];
    for(unsigned pass=0;pass<2;pass++) {
        c->source->subpatches=pass?prepared:NULL;reuse_forget(c);
        memset(hit+pass,0,sizeof *hit);memset(body[pass],0,sizeof body[pass]);
        filters[pass]=(Filter){2166136261u,0,c,nested};
        unsigned before=collision_profile.source_triangles;
        switch(kind) {
        case 0:result[pass]=col_probe(c,a,b,mask,hit+pass);break;
        case 1:result[pass]=col_probe_filtered(c,a,b,mask,accept_ordered,filters+pass,hit+pass);break;
        case 2:result[pass]=col_probe_any(c,a,b,mask);break;
        case 5:result[pass]=col_sphere(c,a,3.f,mask,hit+pass);break;
        default: {
            float old[3]={a[0]-1.f,a[1]+2.f,a[2]-3.f};
            result[pass]=col_body(c,old,a,b,2.5f,mask,body[pass],kind==3?32:3);break;
        }}
        work[pass]=collision_profile.source_triangles-before;
    }
    if(result[0]!=result[1]){fprintf(stderr,"query mismatch kind=%u mask=%u a=%g,%g,%g b=%g,%g,%g result=%d/%d work=%u/%u checks=%u\n",kind,mask,a[0],a[1],a[2],b[0],b[1],b[2],result[0],result[1],work[0],work[1],checks);if(kind>=3)for(unsigned j=0;j<2;j++)for(int i=0;i<result[j];i++)fprintf(stderr,"pass%u tri%d depth%g\n",j,body[j][i].tri,body[j][i].depth);}
    assert(result[0]==result[1]);
    if((kind<2 || kind==5) && result[0])assert(!memcmp(hit,hit+1,sizeof *hit));
    if(kind==3 || kind==4)assert(!memcmp(body[0],body[1],result[0]*sizeof body[0][0]));
    assert(filters[0].hash==filters[1].hash && filters[0].count==filters[1].count);
    if(kind<3){ray_before+=work[0];ray_after+=work[1];}
    else {body_before+=work[0];body_after+=work[1];}
    checks++;
}
static void exercise(const char *path,unsigned count)
{
    Collision c={0};assert(!col_load(&c,path));assert(c.source);
    ColSubpatches *prepared=c.source->subpatches;
    unsigned bytes=prepared?prepared->bytes:0;assert(bytes<=COL_SUBPATCH_MAX_BYTES);
#ifndef JGR_NO_SOURCE_SUBPATCH
    if(!strcmp(path,"stage6.col"))assert(prepared);
#else
    assert(!prepared);
#endif
    ray_before=ray_after=body_before=body_after=0;unsigned start=checks,skip_start=skipped;
    ColTri moving={.v={-20,4,-20,0,4,20,20,4,-20},.mask=65535,.surf=2};
    int handle=col_surface_add(&c,&moving,NULL,1);assert(handle);
    for(unsigned i=0;i<count;i++) {
        const ColTri *t=static_triangle(&c,random32()%c.source->nworld);
        float p[3];for(unsigned k=0;k<3;k++)p[k]=(t->v[k]+t->v[k+3]+t->v[k+6])/3.f;
        float a[3]={p[0]+jitter(5),p[1]+3,p[2]+jitter(5)};
        float b[3]={p[0]+jitter(3),p[1]-1,p[2]+jitter(3)};
        if(i%4==1) { /* short moving obstacle ray */
            a[1]+=8;b[1]+=8;b[0]+=jitter(12);b[2]+=jitter(12);
        } else if(i%4==2) { /* camera rays, including crossed cells */
            a[1]+=14;b[1]+=18;b[0]+=jitter(70);b[2]+=jitter(70);
        } else if(i%4==3) { /* original triangle vertices / exact box faces */
            memcpy(a,t->v,12);memcpy(b,t->v+3,12);a[1]+=3;b[1]-=1;
        }
        unsigned mask=(i%3==0)?99:(i%3==1)?2:0;
        query(&c,prepared,a,b,mask,i%3,i%17==0);
        if(i%3==0){b[0]=a[0]+jitter(5);b[1]=a[1]+7;b[2]=a[2]+jitter(5);query(&c,prepared,a,b,65535,3+i%2,0);}
        if(i%11==0)query(&c,prepared,a,b,65535,5,0);
        if(i%97==0) {
            ColTri previous=moving;
            for(unsigned v=0;v<3;v++){moving.v[v*3]=p[0]+(v==0?-20:v==1?0:20);moving.v[v*3+1]=p[1];moving.v[v*3+2]=p[2]+(v==1?20:-20);}
            assert(col_surface_publish(&c,handle,&moving,&previous,1));
            float from[3]={p[0],p[1]+10,p[2]},to[3]={p[0],p[1]-10,p[2]};
            query(&c,prepared,from,to,65535,0,1);
        }
    }
    assert(col_surface_remove(&c,handle));
    /* Appended static owners preserve the source bank; world replacement
       retires its optional bounds. Allocation/cap refusal is a full fallback. */
    assert(!col_add(&c,&moving,1));
    float a[3]={moving.v[0]+20,moving.v[1]+10,moving.v[2]+5},b[3]={a[0],a[1]-20,a[2]};
    query(&c,prepared,a,b,65535,0,0);col_reset_extra(&c);query(&c,prepared,a,b,65535,1,1);
    printf("%s checks=%u bytes=%u ray_candidates=%llu/%llu body_candidates=%llu/%llu skipped=%u\n",
        path,checks-start,bytes,ray_after,ray_before,body_after,body_before,skipped-skip_start);
    if(prepared)assert(ray_after<ray_before);
    assert(body_after==body_before);
    ColHit expected={0},fallback={0};int want=col_probe(&c,a,b,65535,&expected);
    assert(!col_set_world(&c,&moving,1));assert(!c.source);col_free(&c);
    alloc_fail=1;assert(!col_load(&c,path));assert(c.source && !c.source->subpatches);
    assert(col_probe(&c,a,b,65535,&fallback)==want);
    if(want)assert(!memcmp(&expected,&fallback,sizeof expected));
    col_free(&c);alloc_fail=0;
}
static void throughput(void)
{
    enum {N=4096};struct {float a[3],b[3];} queries[N];
    Collision c={0};assert(!col_load(&c,"stage6.col"));ColSubpatches *prepared=c.source->subpatches;assert(prepared);
    for(unsigned i=0;i<N;i++) {
        const ColTri *tri=static_triangle(&c,random32()%c.source->nworld);
        for(unsigned k=0;k<3;k++)queries[i].a[k]=(tri->v[k]+tri->v[k+3]+tri->v[k+6])/3.f;
        memcpy(queries[i].b,queries[i].a,12);queries[i].a[1]+=3;queries[i].b[1]-=1;
        if(i%3==1){queries[i].a[1]+=8;queries[i].b[1]+=8;queries[i].b[0]+=jitter(12);queries[i].b[2]+=jitter(12);}
        if(i%3==2){queries[i].a[1]+=14;queries[i].b[1]+=18;queries[i].b[0]+=jitter(70);queries[i].b[2]+=jitter(70);}
    }
    double seconds[2]={0};unsigned hashes[2]={0};
    for(unsigned round=0;round<7;round++)for(unsigned order=0;order<2;order++) {
        unsigned pass=(round+order)&1;c.source->subpatches=pass?prepared:NULL;geometry_forget(&c);
        unsigned hash=2166136261u;clock_t start=clock();
        for(unsigned repeat=0;repeat<16;repeat++)for(unsigned i=0;i<N;i++) {
            ColHit hit;int n=col_probe(&c,queries[i].a,queries[i].b,99,&hit);
            hash=(hash^(n?(unsigned)hit.tri:~0u))*16777619u;
        }
        if(round)seconds[pass]+=(double)(clock()-start)/CLOCKS_PER_SEC;hashes[pass]=hash;
    }
    assert(hashes[0]==hashes[1]);c.source->subpatches=prepared;col_free(&c);
    printf("host scalar throughput reference_s=%.6f subpatch_s=%.6f ratio=%.4f (not PSP timing)\n",seconds[0],seconds[1],seconds[1]/seconds[0]);
}
int main(int argc,char **argv)
{
    assert(argc==2 || argc==3);assert(!chdir(argv[1]));
    if(argc==3){throughput();return 0;}
    exercise("stage6.col",9000);
    exercise("stage1.col",1200);exercise("stage2.col",1200);exercise("stage3.col",1200);exercise("stage5.col",2400);
    printf("collision subpatch checks passed: %u exact nearest/any/filtered/body/sphere comparisons, callback order, moving surfaces, world edits and allocation fallback\n",checks);
}
