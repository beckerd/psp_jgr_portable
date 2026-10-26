/* __PSP__ and diagnostics expose real profiler declarations. Deliberately
   do not link their implementations: any ME clock call fails this test. */
#define JGR_SCALAR_SOURCE_TRANSFORM 1
/* Host compiler has no VFPU registers. The scalar path must not reference
   any helper from this unused header; keep the real profiler declarations. */
#define JGR_RENDER_MATH_H
#include "source_trs.h"
#include <assert.h>
#include <stdio.h>
static float sine(int angle){return sinf((float)angle*(6.283185307179586f/65536.f));}
int main(int argc,char **argv)
{
    (void)argv;
    float m[16]={1,0,0,2,0,1,0,3,0,0,1,4,0,0,0,1};
    float p[2][3]={{(float)argc,2,3},{4,5,6}},out[2][3],ref[3];
    const float *matrices[2]={m,m},*points[2]={p[0],p[1]};
    source_point_batch(matrices,points,out,2);
    for(int i=0;i<2;i++)for(int k=0;k<3;k++)assert(out[i][k]==source_point_reference(m+k*4,p[i]));
    source_point(m,p[0],ref);assert(!memcmp(ref,out[0],12));
    float columns[16];for(int r=0;r<4;r++)for(int c=0;c<4;c++)columns[c*4+r]=m[r*4+c];
    source_column_points(columns,p,out,2,2);
    for(int k=0;k<3;k++){assert(out[0][k]==ref[k]);assert(out[1][k]==p[1][k]);}
    int32_t angles[3]={0,16384,0};float scale[3]={1,1,1};
    source_trs_apply(p[0],angles,scale,m,sine);
    for(int k=0;k<3;k++)assert(m[k*4+3]==ref[k]);
    puts("scalar ME transforms have no CPU profiler dependency");
}
