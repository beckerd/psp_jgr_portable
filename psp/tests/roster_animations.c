/* Verify the assembled roster through the same offsets and sampler used by PLAY.
   Count requested heap bytes across load and release, including temporary tables. */
#include <assert.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct {void *ptr;size_t bytes;} allocations[256];
static unsigned allocated;
static size_t live,peak;
static unsigned attempt,fail_at;
static void *record_alloc(void *ptr,size_t bytes)
{
    if(ptr) {
        assert(allocated<sizeof allocations/sizeof *allocations);
        allocations[allocated].ptr=ptr;allocations[allocated++].bytes=bytes;
        live+=bytes;if(live>peak)peak=live;
    }
    return ptr;
}
static void record_free(void *ptr)
{
    if(!ptr)return;
    unsigned i=0;while(i<allocated && allocations[i].ptr!=ptr)i++;
    assert(i<allocated);live-=allocations[i].bytes;allocations[i]=allocations[--allocated];
    free(ptr);
}
static void sceKernelDcacheWritebackAll(void){}
static void sceKernelDcacheWritebackRange(const void *ptr,unsigned bytes){}
static void *roster_alloc(size_t alignment,size_t bytes)
{
    if(++attempt==fail_at)return NULL;
    return record_alloc(memalign(alignment,bytes),bytes);
}
#define JGR_ROSTER_ALLOC roster_alloc
#define malloc(n) record_alloc(malloc(n),(n))
#define calloc(n,s) record_alloc(calloc(n,s),(n)*(s))
#define memalign(a,n) record_alloc(memalign(a,n),(n))
#define free(p) record_free(p)
#include "charanim.c"
#undef free
#undef memalign
#undef calloc
#undef malloc
static void sceGuDrawArray(int prim,int fmt,int count,const void *idx,const void *vert){abort();}

typedef struct {unsigned motions,rows,spans,poses,far_poses;} Checks;
static void compare_keys(const CharSampleCursor *a,const CharSampleCursor *b,unsigned bone,Checks *checks)
{
    const JgcChan *x=a->channels+bone,*y=b->channels+bone;
    assert(x->npos==y->npos && x->nang==y->nang && x->nscl==y->nscl);
    if(x->npos){assert(!memcmp(a->keys+x->off_pos,b->keys+y->off_pos,x->npos*12));checks->spans++;}
    if(x->nang){assert(!memcmp(a->keys+x->off_ang,b->keys+y->off_ang,x->nang*6));checks->spans++;}
    if(x->nscl){assert(!memcmp(a->keys+x->off_scl,b->keys+y->off_scl,x->nscl*12));checks->spans++;}
    checks->rows++;
}
static void compare_model(const Chars *a,int ai,const Chars *b,int bi,int far,Checks *checks)
{
    const JgcChar *x=a->chars+ai,*y=b->chars+bi;
    assert(x->nbones==y->nbones && x->nmotions==y->nmotions);
    assert(!memcmp(x->name,y->name,sizeof x->name));
    for(unsigned i=0;i<x->nmotions;i++) {
        unsigned n=a->motions[x->motion0+i].nframes;
        assert(n==b->motions[y->motion0+i].nframes);
        if(!far)checks->motions++;
        /* Include interpolation, wrap from last to first, and bind defaults. */
        float frame[]={0.f,(float)n*.375f,-.25f,(float)n+1.f};
        for(unsigned t=0;t<sizeof frame/sizeof *frame;t++) {
            CharSampleCursor left,right;
            chars_sample_prepare(a,x,x->motion0+i,frame[t],&left);
            chars_sample_prepare(b,y,y->motion0+i,frame[t],&right);
            for(unsigned j=0;j<x->nbones;j++) {
                if(!far && !t)compare_keys(&left,&right,j,checks);
                CharPose expected,actual;
                chars_sample_prepared(&left,j,&expected);chars_sample_prepared(&right,j,&actual);
                assert(!memcmp(&expected,&actual,sizeof actual));
                if(far)checks->far_poses++;else checks->poses++;
            }
        }
    }
}
int main(int argc,char **argv)
{
    assert(argc>=5);
    Chars original={0},cast={0};
    assert(!chars_load(&original,argv[1]));
    size_t reference_bytes=live;
    for(int arg=4;arg<argc;arg++) {
        unsigned long long mask=strtoull(argv[arg],NULL,0);peak=live;
        if(!strcmp(argv[3],"pressure")) {
            /* Fail each required allocation in turn. Every partial load must
               release its memory before the next attempt on the same Chars. */
            attempt=0;
            assert(!chars_load_roster(&cast,argv[2],mask));
            unsigned required=attempt;chars_free(&cast);
            for(fail_at=1;fail_at<=required;fail_at++) {
                attempt=0;
                assert(chars_load_roster(&cast,argv[2],mask)==-2);
                assert(!cast.h && !cast.base && live==reference_bytes);
            }
            attempt=fail_at=0;
        }
        int result=chars_load_roster(&cast,argv[2],mask);
        if(!strcmp(argv[3],"reject")) {
            assert(result<0 && !cast.base && !cast.h && !cast.motion_data);
        } else {
            assert(!result && cast.resident_mask==mask);
            Checks checks={0};
            for(unsigned i=0;i<51;i++) {
                if(!(mask&(1ULL<<i))){assert(!cast.chars[i].nbones && !cast.chars[i].nmotions);continue;}
                compare_model(&original,i,&cast,i,0,&checks);
                int old_far=chars_source_lod_model(&original,i,2),far=chars_source_lod_model(&cast,i,2);
                assert((old_far==(int)i)==(far==(int)i));
                if(far!=(int)i)compare_model(&original,old_far,&cast,far,1,&checks);
            }
            printf("{\"mask\":%llu,\"bank\":%u,\"live\":%zu,\"peak\":%zu,\"motions\":%u,"
                   "\"rows\":%u,\"key_spans\":%u,\"poses\":%u,\"far_poses\":%u}\n",
                   mask,cast.resident_bytes,live-reference_bytes,peak-reference_bytes,checks.motions,
                   checks.rows,checks.spans,checks.poses,checks.far_poses);
        }
        chars_free(&cast);assert(live==reference_bytes);
    }
    chars_free(&original);assert(!live && !allocated);
}
