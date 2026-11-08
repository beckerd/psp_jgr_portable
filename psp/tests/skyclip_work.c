#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
static unsigned copied;
static void *counted_copy(void *d,const void *s,size_t n){copied+=(unsigned)n;return memcpy(d,s,n);}
#define memcpy counted_copy
#include "skyclip.h"
#include "skyclip_reference.inc"
#undef memcpy
static uint32_t random_state=91823;
static uint32_t random_u(void){random_state=random_state*1664525u+1013904223u;return random_state;}
static float sample(float scale){return ((float)(random_u()&65535)/32768.f-1.f)*scale;}
int main(void)
{
    unsigned cases=0,vertices=0;uint64_t before=0,after=0;
    for(unsigned trial=0;trial<4096;trial++) {
        JgsVert tri[3];float planes[6][4]={{1,0,0,10},{-1,0,0,10},{0,1,0,10},{0,-1,0,10},{0,0,1,1},{0,0,-1,100}};
        unsigned color=random_u();
        for(unsigned i=0;i<3;i++)tri[i]=(JgsVert){.x=sample(100),.y=sample(100),.z=sample(100),
            .u=sample(32),.v=sample(32),.color=trial&1 ? color:random_u()};
        if(trial&2)for(unsigned p=0;p<6;p++)for(unsigned k=0;k<3;k++)planes[p][k]+=sample(.2f);
        for(unsigned mask=0;mask<64;mask++) {
            JgsVert a[27],b[27];unsigned va=0,vb=0;
            copied=0;int na=reference_skyclip_triangle_masked_inner(tri,planes,mask,a,&va);before+=copied;
            copied=0;int nb=skyclip_triangle_masked_inner(tri,planes,mask,b,&vb);after+=copied;
            assert(na==nb && va==vb && !memcmp(a,b,(unsigned)na*sizeof *a));cases++;vertices+=na;
        }
    }
    assert(after<before*3/4);
    printf("clipper checks passed: %u cases, %u identical output vertices, copied bytes %llu -> %llu\n",
        cases,vertices,(unsigned long long)before,(unsigned long long)after);
}
