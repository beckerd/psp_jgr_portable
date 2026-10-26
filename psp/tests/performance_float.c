/* Runs unchanged under host sanitizers and as Allegrex code in a PSP PRX. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "float_bits.h"
#include "ge_matrix.h"
#include "source_float_fast.h"
#include "render_dot.h"
#include "performance_float_reference.inc"
#ifdef __PSP__
#include <pspkernel.h>
PSP_MODULE_INFO("FloatRepresentation",0,1,0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER|THREAD_ATTR_VFPU);
PSP_MAIN_THREAD_STACK_SIZE_KB(64);
#endif
static unsigned seed=91,errors,bit_cases,math_cases;
static unsigned random_u(void){seed=seed*1664525u+1013904223u;return seed;}
static float from_word(unsigned u){float f;memcpy(&f,&u,4);return f;}
static unsigned to_word(float f){unsigned u;memcpy(&u,&f,4);return u;}
static void same(int ok,int ref,float a,float b)
{if(ok!=ref || to_word(a)!=to_word(b))errors++;math_cases++;}
int main(void)
{
    for(unsigned i=0;i<65536;i++) {
        float a[16],b[16];unsigned want[13],got[13];
        for(unsigned k=0;k<16;k++) {
            unsigned u=random_u();a[k]=from_word(u);
            if(jgr_float_bits(a[k])!=u || to_word(jgr_float_from_bits(u))!=u)errors++;
            if(to_word(jgr_float_from_bits(jgr_float_bits(a[k])&0xffffff00u))!=(u&0xffffff00u))errors++;
            bit_cases++;
            /* Normal, varied exponent/sign/cancellation plus zero cases. */
            unsigned v=(u&0x807fffffu)|((100u+random_u()%55)<<23);
            a[k]=from_word(v);b[k]=from_word((random_u()&0x807fffffu)|((100u+random_u()%55)<<23));
            if(k==i%16)a[k]=(i&1) ? -0.f:0.f;
        }
        unsigned command=i&1 ? 0x2a:0x3a,index=(i%8)*12;
        want[0]=(command<<24)|index;
        for(unsigned col=0;col<4;col++)for(unsigned row=0;row<3;row++)want[1+col*3+row]=((command+1)<<24)|(to_word(a[row*4+col])>>8);
        ge_matrix_words(got,command,index,a);if(memcmp(want,got,sizeof got))errors++;
        float x=17.f,y=17.f;int ok=source_fast_fmac(a[0],a[1],a[2],&x,0),ref=reference_fast_fmac(a[0],a[1],a[2],&y,0);same(ok,ref,x,y);
        x=y=17.f;ok=source_fast_fmac(a[0],a[1],a[2],&x,1);ref=reference_fast_fmac(a[0],a[1],a[2],&y,1);same(ok,ref,x,y);
        x=y=17.f;ok=source_fast_dot2(a[0],a[1],a[2],a[3],&x);ref=reference_fast_dot2(a[0],a[1],a[2],a[3],&y);same(ok,ref,x,y);
        x=y=17.f;ok=source_fast_dot3(a,b,&x);ref=reference_fast_dot3(a,b,&y);same(ok,ref,x,y);
        same(1,1,render_dot(a,b,3),reference_render_dot(a,b,3));same(1,1,render_dot(a,b,4),reference_render_dot(a,b,4));
    }
    printf("float representation checks %s: bits=%u math=%u matrices=65536 errors=%u\n",errors ? "FAILED":"passed",bit_cases,math_cases,errors);
#ifdef __PSP__
    FILE *f=fopen("performance-float-result.txt","w");
    if(f){fprintf(f,"bits=%u math=%u matrices=65536 errors=%u\n",bit_cases,math_cases,errors);fclose(f);}
    sceKernelExitGame();
#endif
    return errors ? 1:0;
}
