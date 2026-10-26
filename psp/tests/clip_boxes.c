/* Same fixture runs natively with sanitizers and as Allegrex/VFPU code. */
#include <stdio.h>
#include <stdint.h>
#include <math.h>
#include <float.h>
#include "clip_box_math.h"
#ifdef __PSP__
#include <pspkernel.h>
PSP_MODULE_INFO("CityBoxMath",0,1,0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER|THREAD_ATTR_VFPU);
PSP_MAIN_THREAD_STACK_SIZE_KB(64);
#endif
static unsigned seed=92375,cases,matrix_cases,errors;
static float random_value(void)
{seed=seed*1664525u+1013904223u;return ((int)(seed>>8)-8388608)/8388608.f;}
static int scalar_visible(const float q[6][4],const float c[3],const float e[3])
{
    for(unsigned i=0;i<6;i++) {
        float radius=fabsf(q[i][0])*e[0]+fabsf(q[i][1])*e[1]+fabsf(q[i][2])*e[2];
        if(q[i][0]*c[0]+q[i][1]*c[1]+q[i][2]*c[2]+q[i][3]+radius<-.1f)return 0;
    }
    return 1;
}
static unsigned scalar_guard(const float planes[6][4],const float center[3],const float extent[3],unsigned mask)
{
    for(unsigned k=0;k<3;k++)if(!isfinite(center[k]) || !isfinite(extent[k]) || extent[k]<0)return mask;
    for(unsigned p=0;p<6;p++)if(mask&(1u<<p)) {
        const float *q=planes[p];
        float ax=q[0]*center[0],ay=q[1]*center[1],az=q[2]*center[2];
        float radius=fabsf(q[0])*extent[0]+fabsf(q[1])*extent[1]+fabsf(q[2])*extent[2];
        float distance=ax+ay+az+q[3];
        float margin=.1f+(32.f*FLT_EPSILON)*(1.f+fabsf(ax)+fabsf(ay)+fabsf(az)+fabsf(q[3])+radius);
        if(isfinite(distance) && isfinite(radius) && isfinite(margin) && distance-radius>margin)mask&=~(1u<<p);
    }
    return mask;
}
static void check(float q[6][4],const float c[3],const float e[3],unsigned mask)
{
    ClipMathPlanes packed;clip_math_prepare(&packed,q);
    int expected_visible=scalar_visible(q,c,e);unsigned expected_guard=scalar_guard(q,c,e,mask);
    RenderMathState state;render_math_begin(&state);clip_math_load(&packed);
    int visible=clip_math_box_visible(&packed,c,e);
    unsigned guard=clip_math_box_guard(&packed,c,e,mask);
    /* Box helpers must leave the resident planes intact for adjacent sphere
       tests and later boxes, including callers with a nonzero lane mask. */
    int visible_again=clip_math_box_visible(&packed,c,e);
    render_math_end(&state);
    if(visible!=expected_visible || guard!=expected_guard || visible_again!=visible) {
        if(errors<8)printf("mismatch case=%u visible=%d/%d guard=%u/%u mask=%u\n",cases,visible,expected_visible,guard,expected_guard,mask);
        errors++;
    }
    cases++;
}
static void __attribute__((noinline)) matrix_before(float *out,const float *a,const float *b)
{chars_affine_multiply(out,a,b);}
static void __attribute__((noinline)) matrix_after(float *out,const float *a,const float *b)
{chars_affine_multiply_distinct(out,a,b);}
static void matrix_checks(void)
{
    for(unsigned n=0;n<1200;n++) {
        float before[64][16],after[64][16],root[16]={1,0,0,100,0,1,0,20,0,0,1,50,0,0,0,1};
        for(unsigned bone=0;bone<64;bone++) {
            float local[16];
            for(unsigned k=0;k<16;k++)local[k]=random_value()*(k%4==3 ? 20.f:.5f);
            if(bone%3==0)for(unsigned k=0;k<12;k++)if(k%4!=3 && k%5)local[k]=(k&1) ? -0.f:0.f;
            local[12]=local[13]=local[14]=0;local[15]=1;
            unsigned parent=bone ? (bone-1)/2:0;
            matrix_before(before[bone],bone ? before[parent]:root,local);
            matrix_after(after[bone],bone ? after[parent]:root,local);
            if(memcmp(before[bone],after[bone],64))errors++;
            matrix_cases++;
        }
    }
}
int main(void)
{
    for(unsigned n=0;n<18000;n++) {
        float q[6][4],c[3],e[3];
        for(unsigned k=0;k<3;k++){c[k]=random_value()*100000;e[k]=fabsf(random_value())*1000;}
        for(unsigned p=0;p<6;p++) {
            for(unsigned k=0;k<3;k++)q[p][k]=random_value();
            q[p][3]=random_value()*100000;
        }
        /* Move one plane across both rejection and guard-refinement edges,
           exercising each axis, sub-ULP neighbours and exact equality. */
        if(n%3) {
            unsigned p=n%6;
            float d=q[p][0]*c[0]+q[p][1]*c[1]+q[p][2]*c[2];
            float r=fabsf(q[p][0])*e[0]+fabsf(q[p][1])*e[1]+fabsf(q[p][2])*e[2];
            q[p][3]=-d+(n%3==1 ? -r-.1f:r+.1f);
            q[p][3]=nextafterf(q[p][3],n&1 ? INFINITY:-INFINITY);
        }
        check(q,c,e,n&63u);
    }
    const float special[]={NAN,INFINITY,-INFINITY,FLT_MAX,-FLT_MAX,0.f,-0.f};
    for(unsigned k=0;k<sizeof special/sizeof *special;k++)for(unsigned slot=0;slot<30;slot++) {
        float q[6][4]={{1,0,0,10},{-1,0,0,10},{0,1,0,10},{0,-1,0,10},{0,0,1,10},{0,0,-1,10}};
        float c[3]={0},e[3]={1,2,3};
        if(slot<24)q[slot/4][slot%4]=special[k];
        else if(slot<27)c[slot-24]=special[k];else e[slot-27]=special[k];
        check(q,c,e,63);
    }
    matrix_checks();
    printf("city box and ME matrix checks %s: cases=%u matrices=%u errors=%u VFPU=%d\n",errors ? "FAILED":"passed",cases,matrix_cases,errors,CLIP_MATH_VFPU);
#ifdef __PSP__
    FILE *f=fopen("clip-boxes-result.txt","w");
    if(f){fprintf(f,"cases=%u matrices=%u errors=%u VFPU=%d\n",cases,matrix_cases,errors,CLIP_MATH_VFPU);fclose(f);}
    sceKernelExitGame();
#endif
    return errors ? 1:0;
}
