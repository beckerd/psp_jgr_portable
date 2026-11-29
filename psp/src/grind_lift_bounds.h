#ifndef JGR_GRIND_LIFT_BOUNDS_H
#define JGR_GRIND_LIFT_BOUNDS_H
#include "char_material_bounds.h"
#include <math.h>
static inline void grind_lift_world_box(const JgcChar *ch,const CharMaterialBounds *boxes,const float (*matrices)[16],
                                 CharBindBound *out)
{
    CharBindBound bound={.low={INFINITY,INFINITY,INFINITY},.high={-INFINITY,-INFINITY,-INFINITY}};
    out->valid=0;
    for(unsigned i=0;i<ch->nbones;i++) {
        const CharMaterialBounds *local=boxes+ch->bone0+i;
        if(local->extent[0]<0)continue;
        for(unsigned axis=0;axis<3;axis++) {
            const float *r=matrices[i]+4*axis;
            float center=r[3],extent=0.f,magnitude=fabsf(r[3]);
            for(unsigned k=0;k<3;k++){
                float v=r[k]*local->center[k];
                center+=v;extent+=fabsf(r[k])*local->extent[k];magnitude+=fabsf(v);
            }
            extent+=.05f+(magnitude+extent)*2e-5f;
            float low=center-extent,high=center+extent;
            if(!isfinite(low) || !isfinite(high))return;
            if(low<bound.low[axis])bound.low[axis]=low;
            if(high>bound.high[axis])bound.high[axis]=high;
        }
    }
    bound.valid=bound.low[0]<=bound.high[0];*out=bound;
}
/* Negative means a nonfinite input; match the ordinary fail-open test. */
static inline int material_bound_plane_outside(const CharBindBound *b,const float q[4])
{
    float d=q[3],magnitude=fabsf(q[3]);
    for(unsigned axis=0;axis<3;axis++){
        float v=q[axis]*(q[axis]<0 ? b->low[axis]:b->high[axis]);
        d+=v;magnitude+=fabsf(v);
    }
    if(!isfinite(d) || !isfinite(magnitude))return -1;
    return d<-(.05f+magnitude*2e-5f);
}
#endif
