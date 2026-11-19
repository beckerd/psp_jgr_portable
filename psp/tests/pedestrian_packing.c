/* Compare ordered triples independently across the native CPU/ME plan.
   Test current compact strips and previously generated JPN1 sidecars. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ped_render_job.h"
#include "../src/char_ped_repack.inc"

typedef struct {unsigned short a,b,c;} Triangle;
static unsigned expand(const unsigned short *idx,const PedNativeGroup *g,Triangle *out)
{
    unsigned n=0;
    for(unsigned i=0;i<g->nindices;i++)assert(idx[i]<g->nvertices);
    if(!g->strip) {
        assert(g->nindices%3==0);
        for(unsigned i=0;i<g->nindices;i+=3)out[n++]=(Triangle){idx[i],idx[i+1],idx[i+2]};
    } else for(unsigned i=0;i+2<g->nindices;i++) {
        unsigned short a=idx[i],b=idx[i+1],c=idx[i+2];
        if(a==b || a==c || b==c)continue;
        out[n++]=i&1 ? (Triangle){b,a,c}:(Triangle){a,b,c};
    }
    return n;
}

static unsigned checks,indices_before,indices_after,bytes_after,connectors_before,triangles;
static void check(const unsigned short *idx,const PedNativeGroup *g,unsigned width)
{
    unsigned short indices[PED_NATIVE_MAX_INDICES*3+2];unsigned first=1;
    unsigned needed=ped_native_plan_count(g);assert(needed<=PED_NATIVE_MAX_INDICES*3);
    indices[0]=indices[1+needed]=0xfeca;
    PedNativeGroup packed;
    ped_native_plan_group(&packed,(unsigned char *)(indices+first),width,g,idx,first);
    assert(indices[0]==0xfeca && indices[1+needed]==0xfeca);
    if(width==1)for(unsigned j=needed;j;j--)indices[first+j-1]=((unsigned char *)(indices+first))[j-1];
    assert(packed.first_index==first && packed.nindices==needed);
    assert(packed.tex==g->tex && packed.flags==g->flags && packed.first_vertex==g->first_vertex &&
           packed.nvertices==g->nvertices && packed.triangles==g->triangles);
    Triangle src[PED_NATIVE_MAX_INDICES],after[PED_NATIVE_MAX_INDICES];
    unsigned n=expand(idx+g->first_index,g,src);
    assert(n==g->triangles && expand(indices+first,&packed,after)==n && !memcmp(src,after,n*sizeof *src));
    assert((packed.strip ? packed.nindices-2:packed.nindices/3)==n);
    if(g->strip && g->nindices>=2)connectors_before+=g->nindices-2-n;
    indices_before+=g->nindices;indices_after+=needed;bytes_after+=width*needed;triangles+=n;checks++;
}

int main(int argc,char **argv)
{
    unsigned random=0x37abcu;
    for(unsigned trial=0;trial<1000;trial++) {
        unsigned n=3+trial%500;unsigned short idx[512];Triangle scratch[512];
        for(unsigned i=0;i<n;i++){random=random*1664525u+1013904223u;idx[i]=(random>>24)%16;}
        PedNativeGroup g={.nvertices=16,.nindices=n,.strip=1};
        g.triangles=expand(idx,&g,scratch);check(idx,&g,1);check(idx,&g,2);
        g.strip=0;g.nindices-=g.nindices%3;g.triangles=g.nindices/3;check(idx,&g,1);check(idx,&g,2);
    }
    checks=indices_before=indices_after=bytes_after=connectors_before=triangles=0;
    for(int i=1;i<argc;i++) {
        FILE *f=fopen(argv[i],"rb");assert(f);
        unsigned char file[48*1024] __attribute__((aligned(16)));
        size_t bytes=fread(file,1,sizeof file,f);assert(feof(f));fclose(f);
        const PedNativeHeader *h=(const void *)file;
        assert(h->bytes==bytes && !memcmp(h->magic,"JPN1",4));
        const PedNativeModel *m=(const void *)(file+h->off_models);
        for(unsigned ci=0;ci<h->nmodels;ci++) {
            const PedNativeGroup *g=(const void *)(file+m[ci].off_groups);
            unsigned width=1;for(unsigned gi=0;gi<m[ci].ngroups;gi++)if(g[gi].nvertices>256)width=2;
            for(unsigned gi=0;gi<m[ci].ngroups;gi++)check((const void *)(file+m[ci].off_indices),g+gi,width);
        }
    }
    printf("pedestrian packing checks passed: groups=%u authored=%u indices=%u->%u bytes=%u->%u connectors=%u->0\n",
           checks,triangles,indices_before,indices_after,2*indices_before,bytes_after,connectors_before);
    return 0;
}
