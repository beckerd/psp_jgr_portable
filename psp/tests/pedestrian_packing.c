/* Repacking changes only strip connectors and index layout. Compare complete
   ordered triples independently, including winding and the last vertex, on
   synthetic edge cases and every resident pedestrian sidecar. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ped_render_job.h"
static unsigned char ped_native_file[48*1024] __attribute__((aligned(64)));
static int fail_alloc;
static void *repack_alloc(size_t bytes){return fail_alloc ? NULL:malloc(bytes);}
#define malloc repack_alloc
#include "../src/char_ped_repack.inc"
#undef malloc

typedef struct {unsigned short a,b,c;} Triangle;
static unsigned expand(const unsigned char *file,const PedNativeModel *m,
                       const PedNativeGroup *g,Triangle *out)
{
    const unsigned short *idx=(const void *)(file+m->off_indices);idx+=g->first_index;
    unsigned count=0;
    for(unsigned i=0;i<g->nindices;i++)assert(idx[i]<g->nvertices);
    if(!g->strip) {
        assert(!(g->nindices%3));
        for(unsigned i=0;i<g->nindices;i+=3)out[count++]=(Triangle){idx[i],idx[i+1],idx[i+2]};
    } else for(unsigned i=0;i+2<g->nindices;i++) {
        unsigned short a=idx[i],b=idx[i+1],c=idx[i+2];
        if(a==b || a==c || b==c)continue;
        out[count++]=i&1 ? (Triangle){b,a,c}:(Triangle){a,b,c};
    }
    assert(count==g->triangles);return count;
}
static unsigned checks,indices_before,indices_after,connectors_before,connectors_after;
static void compare(const unsigned char *before)
{
    const PedNativeHeader *h=(const void *)before;
    unsigned char allowed[sizeof ped_native_file]={0};
    assert(h->bytes<=sizeof ped_native_file && !memcmp(h,ped_native_file,sizeof *h));
    for(unsigned ci=0;ci<h->nmodels;ci++) {
        const PedNativeModel *a=(const void *)(before+h->off_models+ci*sizeof *a);
        const PedNativeModel *b=(const void *)(ped_native_file+h->off_models+ci*sizeof *b);
        PedNativeModel expected=*a;expected.nindices=b->nindices;
        assert(!memcmp(&expected,b,sizeof expected) && b->nindices<=a->nindices);
        memset(allowed+h->off_models+ci*sizeof *a+offsetof(PedNativeModel,nindices),1,2);
        memset(allowed+a->off_indices,1,a->nindices*2);
        for(unsigned gi=0;gi<a->ngroups;gi++) {
            const PedNativeGroup *ga=(const void *)(before+a->off_groups+gi*sizeof *ga);
            const PedNativeGroup *gb=(const void *)(ped_native_file+b->off_groups+gi*sizeof *gb);
            PedNativeGroup expected=*ga;
            expected.first_index=gb->first_index;expected.nindices=gb->nindices;expected.strip=gb->strip;
            assert(!memcmp(&expected,gb,sizeof expected));
            assert(gb->nindices<=ga->nindices && gb->first_index+gb->nindices<=b->nindices);
            unsigned at=a->off_groups+gi*sizeof *ga;
            memset(allowed+at+offsetof(PedNativeGroup,first_index),1,4);
            memset(allowed+at+offsetof(PedNativeGroup,strip),1,2);
            Triangle original[PED_NATIVE_MAX_INDICES],packed[PED_NATIVE_MAX_INDICES];
            unsigned n=expand(before,a,ga,original);
            assert(expand(ped_native_file,b,gb,packed)==n && !memcmp(original,packed,n*sizeof *original));
            indices_before+=ga->nindices;indices_after+=gb->nindices;
            connectors_before+=ga->strip && ga->nindices>=2 ? ga->nindices-2-n:0;
            connectors_after+=gb->strip && gb->nindices>=2 ? gb->nindices-2-n:0;
            checks++;
        }
    }
    for(unsigned i=0;i<h->bytes;i++)if(!allowed[i])assert(before[i]==ped_native_file[i]);
}
static void check(void)
{
    unsigned char before[sizeof ped_native_file];memcpy(before,ped_native_file,sizeof before);
    fail_alloc=1;ped_native_repack();assert(!memcmp(before,ped_native_file,sizeof before));fail_alloc=0;
    ped_native_repack();compare(before);
    memcpy(before,ped_native_file,sizeof before);ped_native_repack();
    assert(!memcmp(before,ped_native_file,sizeof before)); /* Idempotent. */
}
static void fixture(const unsigned short *indices,unsigned count,unsigned strip)
{
    memset(ped_native_file,0xa5,sizeof ped_native_file);
    PedNativeHeader *h=(void *)ped_native_file;
    *h=(PedNativeHeader){.magic="JPN1",.version=1,.nmodels=1,.off_models=32,.bytes=80+count*2};
    PedNativeModel *m=(void *)(ped_native_file+32);
    *m=(PedNativeModel){.ngroups=1,.nindices=count,.off_groups=64,.off_indices=80};
    PedNativeGroup *g=(void *)(ped_native_file+64);
    *g=(PedNativeGroup){.nvertices=512,.nindices=count,.tex=3,.flags=8,.strip=strip};
    memcpy(ped_native_file+80,indices,count*2);
    if(!strip)g->triangles=count/3;
    else for(unsigned i=2;i<count;i++)
        g->triangles+=indices[i]!=indices[i-1] && indices[i]!=indices[i-2] && indices[i-1]!=indices[i-2];
}
static void synthetic(void)
{
    unsigned short separated[]={0,1,2,2,3,3,3,4,5};
    fixture(separated,9,1);check();
    PedNativeGroup *g=(void *)(ped_native_file+64);assert(!g->strip && g->nindices==6);
    unsigned short negative[]={0,0,1,2,3,4,4,5,5,6,7};fixture(negative,11,1);check();
    unsigned short list[]={0,1,2,2,1,3,2,3,4};fixture(list,9,0);check();
    g=(void *)(ped_native_file+64);assert(g->strip && g->nindices==5);
    /* More than 341 visible triangles cannot fit the bounded helper. */
    unsigned short large[1200];for(unsigned i=0;i<1200;i++)large[i]=i%500;
    fixture(large,1200,1);check();g=(void *)(ped_native_file+64);assert(g->nindices==1200);
    /* Model-level fallback must not partially replace overlapping spans. */
    fixture(list,9,0);
    PedNativeHeader *h=(void *)ped_native_file;PedNativeModel *m=(void *)(ped_native_file+32);
    g=(void *)(ped_native_file+64);g[1]=g[0];m->ngroups=2;m->off_indices=96;
    h->bytes=114;memcpy(ped_native_file+96,list,sizeof list);check();
    assert(m->nindices==9 && g[0].nindices==9 && g[1].nindices==9);
    /* Malformed triangle count: no commit even after earlier work. */
    PedNativeRepack work;unsigned char before[sizeof ped_native_file];
    fixture(separated,9,1);g=(void *)(ped_native_file+64);g->triangles++;
    memcpy(before,ped_native_file,sizeof before);
    assert(!ped_native_repack_model(ped_native_file,(void *)(ped_native_file+32),&work));
    assert(!memcmp(before,ped_native_file,sizeof before));
    unsigned random=0x37abcu;
    for(unsigned trial=0;trial<1000;trial++) {
        unsigned n=3+trial%500;unsigned short indices[512];
        for(unsigned i=0;i<n;i++){random=random*1664525u+1013904223u;indices[i]=(random>>24)%16;}
        fixture(indices,n,1);check();
    }
}
int main(int argc,char **argv)
{
    synthetic();indices_before=indices_after=connectors_before=connectors_after=0;
    for(int i=1;i<argc;i++) {
        FILE *f=fopen(argv[i],"rb");assert(f);memset(ped_native_file,0,sizeof ped_native_file);
        size_t bytes=fread(ped_native_file,1,sizeof ped_native_file,f);assert(feof(f));fclose(f);
        const PedNativeHeader *h=(const void *)ped_native_file;
        assert(bytes==h->bytes && !memcmp(h->magic,"JPN1",4));
        check();
    }
    printf("pedestrian packing checks passed: %u groups, indices %u -> %u, connectors %u -> %u\n",
           checks,indices_before,indices_after,connectors_before,connectors_after);
    return 0;
}
