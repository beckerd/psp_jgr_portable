/* Frozen-clipper equivalence at boundaries and randomized finite geometry. */
#include <assert.h>
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#ifdef JGR_TEST_COUNT_CLIP_WORK
static uint64_t clip_distance_calls,clip_copy_bytes;
static void *clip_counted_memcpy(void *dst,const void *src,size_t n)
{clip_copy_bytes+=n;return memcpy(dst,src,n);}
#define memcpy clip_counted_memcpy
#include "shadow_clip_counted.h"
#include "shadow_clip_reference_counted.inc"
#undef memcpy
#else
#include "shadow_clip.h"
#include "shadow_clip_reference.inc"
#endif
#include "shadow_clip_checks.inc"

static uint32_t seed=0x17321fe9;
static uint32_t random_word(void){seed=seed*1664525u+1013904223u;return seed;}
static float random_float(void){return ((int)(random_word()>>8)-8388608)/8388608.f;}
static void projection(float p[16],unsigned which)
{
    float near=which&1?8.f:1.f,far=which&1?1500.f:10.f;
    memset(p,0,64);p[0]=which&2?.91f:1.f;p[5]=which&2?1.61f:1.f;
    p[10]=-(far+near)/(far-near);p[11]=-2*far*near/(far-near);p[14]=-1;
    /* Also exercise an off-axis projection without assuming sparse planes. */
    if(which&4){p[2]=.127f;p[6]=-.213f;}
}
static void compare_mask(const ShadowClip *c,const float triangle[3][3],unsigned mask)
{
    ShadowClipOutput expected={0},actual={0};
    reference_shadow_clip_emit(c,triangle,mask,shadow_clip_collect,&expected);
    shadow_clip_emit(c,triangle,mask,shadow_clip_collect,&actual);
    assert(expected.count==actual.count);
    assert(!memcmp(expected.vertex,actual.vertex,expected.count*12));
}
int main(void)
{
    unsigned checks=0,mask_checks=0;
    for(unsigned which=0;which<8;which++) {
        float p[16];projection(p,which);ShadowClip c,old;
        shadow_clip_setup(&c,p);reference_shadow_clip_setup(&old,p);
        assert(!memcmp(c.p,old.p,sizeof c.p) && !memcmp(c.far_center,old.far_center,sizeof c.far_center));
        assert(c.perspective==!(which&4));
        for(unsigned plane=0;plane<6;plane++)for(unsigned offset=0;offset<3;offset++) {
            float triangle[3][3]={{-2,-2,-6},{2,-2,-6},{0,2,-6}};
            unsigned axis=0;for(unsigned k=1;k<3;k++)if(fabsf(c.p[plane][k])>fabsf(c.p[plane][axis]))axis=k;
            for(unsigned i=0;i<3;i++) {
                triangle[i][axis]=0;
                float at=-shadow_clip_distance(c.p[plane],triangle[i])/c.p[plane][axis];
                triangle[i][axis]=offset==0?at:nextafterf(at,offset==1?INFINITY:-INFINITY);
            }
            shadow_clip_check_triangle(&c,triangle);checks++;
            for(unsigned mask=0;mask<64;mask++){compare_mask(&c,triangle,mask);mask_checks++;}
        }
        for(unsigned trial=0;trial<20000;trial++) {
            float triangle[3][3],scale=which&1?2000.f:16.f;
            for(unsigned i=0;i<3;i++)for(unsigned k=0;k<3;k++)triangle[i][k]=random_float()*scale;
            if(trial%7==0)for(unsigned i=0;i<3;i++)triangle[i][2]=-fabsf(triangle[i][2]);
            if(trial%11==0)for(unsigned i=0;i<3;i++)triangle[i][trial%2]*=1000.f;
            if(trial%13==0)memcpy(triangle[2],triangle[0],12); /* degenerate edge */
            if(trial%17==0)triangle[0][trial%3]=-0.f;
            shadow_clip_check_triangle(&c,triangle);checks++;
            if(trial%100==0)for(unsigned mask=0;mask<64;mask++){compare_mask(&c,triangle,mask);mask_checks++;}
        }
    }
#ifdef JGR_TEST_COUNT_CLIP_WORK
    uint64_t calls[2]={0},bytes[2]={0};
    /* Same input sequence for both implementations. Counts exclude output
       collection and measure work, not wall time or PSP frame savings. */
    for(unsigned pass=0;pass<2;pass++) {
        seed=0x17321fe9;float p[16];projection(p,1);ShadowClip c;shadow_clip_setup(&c,p);
        clip_distance_calls=clip_copy_bytes=0;
        for(unsigned trial=0;trial<10000;trial++) {
            float triangle[3][3];ShadowClipOutput out={0};
            for(unsigned i=0;i<3;i++)for(unsigned k=0;k<3;k++)triangle[i][k]=random_float()*2000.f;
            if(pass)shadow_clip_triangle(&c,triangle,shadow_clip_collect,&out);
            else reference_shadow_clip_triangle(&c,triangle,shadow_clip_collect,&out);
        }
        calls[pass]=clip_distance_calls;bytes[pass]=clip_copy_bytes;
    }
    assert(calls[1]<calls[0] && bytes[1]<bytes[0]);
    printf("clip work: plane evaluations %llu -> %llu; internal copy bytes %llu -> %llu\n",
        (unsigned long long)calls[0],(unsigned long long)calls[1],
        (unsigned long long)bytes[0],(unsigned long long)bytes[1]);
#endif
    printf("shadow clip checks passed: %u triangles, %u explicit masks\n",checks,mask_checks);
    return 0;
}
