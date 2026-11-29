#ifndef JGR_CHAR_MATERIAL_CODES_H
#define JGR_CHAR_MATERIAL_CODES_H
#include "char_material_bounds.h"
#include <math.h>

/* Classify one owner-local bound using its current posed matrix. Both
   rendering cores use these exact plane, padding and rounding rules. */
static inline void material_owner_guard_codes(const float m[16],float radius,
    const CharMaterialBounds *box,const float planes[6][4],unsigned char *cross,unsigned char *outside)
{
    *outside=0;
    if(radius<0){*cross=63;return;}
    *cross=0;
    float center[3]={m[3],m[7],m[11]};
    float rounding[3]={0};
    if(box) {
        if(box->extent[0]<0){*cross=63;return;}
        for(unsigned a=0;a<3;a++) {
            center[a]=m[a*4]*box->center[0]+m[a*4+1]*box->center[1]+m[a*4+2]*box->center[2]+m[a*4+3];
            rounding[a]=fabsf(m[a*4]*box->center[0])+fabsf(m[a*4+1]*box->center[1])+fabsf(m[a*4+2]*box->center[2])+fabsf(m[a*4+3]);
        }
    }
    for(unsigned p=0;p<6;p++) {
        const float *q=planes[p];
        float d=q[0]*center[0]+q[1]*center[1]+q[2]*center[2]+q[3],extent=0;
        if(box) {
            for(unsigned axis=0;axis<3;axis++)extent+=fabsf(q[0]*m[axis]+q[1]*m[4+axis]+q[2]*m[8+axis])*box->extent[axis];
            float magnitude=fabsf(q[0])*rounding[0]+fabsf(q[1])*rounding[1]+fabsf(q[2])*rounding[2]+fabsf(q[3]);
            extent+=.05f+(magnitude+extent)*1e-5f;
        } else {
            for(unsigned axis=0;axis<3;axis++)extent+=fabsf(q[0]*m[axis]+q[1]*m[4+axis]+q[2]*m[8+axis]);
            extent=radius*extent+.05f+(fabsf(d)+fabsf(q[3])+radius*extent)*1e-5f;
        }
        if(!isfinite(d) || !isfinite(extent)){*cross=63;*outside=0;break;}
        if(d<=extent)*cross|=1u<<p;
        if(d < -extent)*outside|=1u<<p;
    }
}
static inline void material_bound_codes(const float min[3],const float max[3],const float planes[6][4],unsigned *cross,unsigned *outside)
{
    *cross=*outside=0;if(!planes)return;
    for(unsigned p=0;p<6;p++) {
        const float *q=planes[p];float low=q[3],high=q[3],magnitude=fabsf(q[3]);
        for(unsigned k=0;k<3;k++) {
            float a=q[k]*min[k],b=q[k]*max[k];
            low+=q[k]<0 ? b:a;high+=q[k]<0 ? a:b;magnitude+=fabsf(a)+fabsf(b);
        }
        if(!isfinite(low) || !isfinite(high) || !isfinite(magnitude)){*cross=63;*outside=0;return;}
        float pad=.05f+magnitude*2e-5f;
        if(low<=pad)*cross|=1u<<p;
        if(high < -pad)*outside|=1u<<p;
    }
}
#endif
