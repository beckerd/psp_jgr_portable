#ifndef JGR_STAGE_PLANE_PROOF_H
#define JGR_STAGE_PLANE_PROOF_H
#include <math.h>
#include "stage.h"
/* Bound a plane-equation change over existing immutable batch bounds.
   Direction -1 preserves inside certificates, +1 preserves outside ones;
   zero preserves both signs. A certain vertex started strictly farther
   than margin from its plane. Its sign survives while the worst adverse
   change PLUS the world-coordinate rounding allowance is below margin.
   Halving margin again discarded safe certificates during camera motion;
   the explicit rounding allowance already reserves the numerical slack.
   Callers supply the renderer's normalized planes and finite batch bounds. */
static int stage_plane_proof(const StageBatchBound *b,const float (*old)[4],
    const float (*now)[4],unsigned mask,float margin,int direction,const float extent[3])
{
    float ex=extent ? extent[0]:b->r,ey=extent ? extent[1]:b->r,ez=extent ? extent[2]:b->r;
    for(unsigned bits=mask;bits;bits&=bits-1) {
        unsigned p=(unsigned)__builtin_ctz(bits);const float *a=old[p],*q=now[p];
        float x=q[0]-a[0],y=q[1]-a[1],z=q[2]-a[2];
        float center=x*b->cx+y*b->cy+z*b->cz+(q[3]-a[3]);
        float change=(direction ? direction*center:fabsf(center))+
            ex*fabsf(x)+ey*fabsf(y)+ez*fabsf(z);
        float error=.25f+2e-4f*(fabsf(b->cx)+fabsf(b->cy)+fabsf(b->cz)+
            3.f*b->r+fabsf(q[3])+fabsf(a[3]));
        if(!isfinite(change) || !(change+error<margin))return 0;
    }
    return 1;
}
#endif
