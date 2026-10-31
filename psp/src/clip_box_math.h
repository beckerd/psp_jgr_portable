#ifndef JGR_CLIP_BOX_MATH_H
#define JGR_CLIP_BOX_MATH_H
#include "clip_math.h"
#include <float.h>

/* Four independent box/plane tests, with scalar expression order retained.
   The caller owns M0..M2/CC and has loaded p once for the whole loop. Boxes
   have 24-byte stride: use scalar loads, never unaligned quad loads. */
#if CLIP_MATH_VFPU
static inline unsigned clip_box_four_margin(const ClipMathPlanes *p,const float center[3],
                                     const float extent[3],unsigned group,int guard,float *slack,int accepted_margin)
{
    (void)p;typedef struct {float v[3];} Three;
    float distance[4] __attribute__((aligned(16)));
    const float epsilon=32.f*FLT_EPSILON,pad=.1f,negative_pad=-.1f;
    unsigned result;
    __asm__ volatile("lv.s S200, 0 + %0\nlv.s S201, 4 + %0\nlv.s S202, 8 + %0\n"
                     : : "m"(*(const Three *)center) : "memory");
#define BOX_DISTANCE(X,Y,Z,W) \
    __asm__ volatile( \
        "vscl.q C210, " X ", S200\nvscl.q C220, " Y ", S201\n" \
        "vadd.q C210, C210, C220\nvscl.q C220, " Z ", S202\n" \
        "vadd.q C210, C210, C220\nvadd.q C210, C210, " W "\n" \
        "sv.q C210, %0\n" : "=m"(distance) : : "memory")
#define BOX_GUARD_DISTANCE(X,Y,Z,W) \
    __asm__ volatile( \
        "vscl.q C210, " X ", S200\nvabs.q C230, C210\nvone.q C220\nvadd.q C230, C220, C230\n" \
        "vscl.q C220, " Y ", S201\nvadd.q C210, C210, C220\nvabs.q C220, C220\nvadd.q C230, C230, C220\n" \
        "vscl.q C220, " Z ", S202\nvadd.q C210, C210, C220\nvabs.q C220, C220\nvadd.q C230, C230, C220\n" \
        "vadd.q C210, C210, " W "\nvabs.q C220, " W "\nvadd.q C230, C230, C220\n" \
        "sv.q C210, %0\n" : "=m"(distance) : : "memory")
    if(guard) {
        if(!group){BOX_GUARD_DISTANCE("C000","C010","C020","C030");}
        else {BOX_GUARD_DISTANCE("C100","C110","C120","C130");}
    } else {
        if(!group){BOX_DISTANCE("C000","C010","C020","C030");}
        else {BOX_DISTANCE("C100","C110","C120","C130");}
    }
#undef BOX_DISTANCE
#undef BOX_GUARD_DISTANCE
#define BOX_RADIUS(X,Y,Z) \
    __asm__ volatile( \
        "lv.s S203, 0 + %0\nvabs.q C220, " X "\nvscl.q C210, C220, S203\n" \
        "lv.s S203, 4 + %0\nvabs.q C220, " Y "\nvscl.q C220, C220, S203\nvadd.q C210, C210, C220\n" \
        "lv.s S203, 8 + %0\nvabs.q C220, " Z "\nvscl.q C220, C220, S203\nvadd.q C210, C210, C220\n" \
        : : "m"(*(const Three *)extent) : "memory")
    if(!group){BOX_RADIUS("C000","C010","C020");}
    else {BOX_RADIUS("C100","C110","C120");}
#undef BOX_RADIUS
    if(guard) {
        __asm__ volatile(
            "vadd.q C230, C230, C210\nlv.s S203, %2\nvscl.q C230, C230, S203\n"
            "lv.s S203, %3\nvone.q C220\nvscl.q C220, C220, S203\nvadd.q C230, C220, C230\n"
            "lv.q C220, %1\nvsub.q C210, C220, C210\nvcmp.q GT, C210, C230\nvnop\nmfvc %0, $131\n"
            : "=r"(result) : "m"(distance),"m"(epsilon),"m"(pad) : "memory");
    } else {
        __asm__ volatile(
            "lv.q C220, %1\nvadd.q C210, C220, C210\nlv.s S203, %2\nvone.q C220\n"
            "vscl.q C220, C220, S203\nvcmp.q LT, C210, C220\nvnop\nmfvc %0, $131\n"
            : "=r"(result) : "m"(distance),"m"(negative_pad) : "memory");
    }
    if(slack && (accepted_margin || (result&(group ? 3u:15u)))) {
        if(guard)__asm__ volatile("vsub.q C210, C210, C230\nvabs.q C210, C210\n" ::: "memory");
        else __asm__ volatile("vsub.q C210, C210, C220\n" ::: "memory");
        if(!group)__asm__ volatile("vmin.q C210, C210, C210[y,x,w,z]\nvmin.q C210, C210, C210[z,w,x,y]\n" ::: "memory");
        else __asm__ volatile("vmin.s S210, S210, S211\n" ::: "memory");
        if(!guard && (result&(group ? 3u:15u)))__asm__ volatile("vneg.s S210, S210\n" ::: "memory");
        __asm__ volatile("sv.s S210, %0\n" : "=m"(*slack) : : "memory");
    }
    return result&15u;
}
#else
static inline unsigned clip_box_four_margin(const ClipMathPlanes *p,const float center[3],
                                     const float extent[3],unsigned group,int guard,float *slack,int accepted_margin)
{
    const float (*q)[4]=p->coefficient[group];unsigned result=0;float minimum=FLT_MAX;
    (void)accepted_margin;unsigned samples=group ? 3u:15u;
    for(unsigned k=0;k<4;k++) {
        float ax=q[0][k]*center[0],ay=q[1][k]*center[1],az=q[2][k]*center[2];
        float radius=fabsf(q[0][k])*extent[0]+fabsf(q[1][k])*extent[1]+fabsf(q[2][k])*extent[2];
        float distance=ax+ay+az+q[3][k];
        if(guard) {
            float margin=.1f+(32.f*FLT_EPSILON)*(1.f+fabsf(ax)+fabsf(ay)+fabsf(az)+fabsf(q[3][k])+radius);
            if(distance-radius>margin)result|=1u<<k;
            float gap=fabsf(distance-radius-margin);if((samples&(1u<<k)) && gap<minimum)minimum=gap;
        } else if(distance+radius<-.1f)result|=1u<<k;
        if(!guard && (samples&(1u<<k))){float gap=distance+radius+.1f;if(gap<minimum)minimum=gap;}
    }
    if(slack)*slack=!guard && (result&(group ? 3u:15u)) ? -minimum:minimum;
    return result;
}
#endif
static inline unsigned clip_box_four(const ClipMathPlanes *p,const float center[3],
                                     const float extent[3],unsigned group,int guard)
{return clip_box_four_margin(p,center,extent,group,guard,NULL,0);}
/* Certificate creation consumes distances/support already calculated by
   the exact test. Uncertain margins never replace the ordinary result. */
static inline int clip_math_box_certificate(const ClipMathPlanes *p,const float center[3],
                                            const float extent[3],float *slack)
{
    float first,last;
    unsigned a=clip_box_four_margin(p,center,extent,0,0,&first,1);
    if(a){*slack=first;return -1;}
    unsigned b=clip_box_four_margin(p,center,extent,1,0,&last,1)&3u;
    if(b){*slack=last;return -1;}
    *slack=first<last ? first:last;
    for(unsigned k=0;k<3;k++)if(!isfinite(center[k]) || !isfinite(extent[k]) || extent[k]<0){*slack=0;return 63;}
    a=clip_box_four_margin(p,center,extent,0,1,&first,1);
    b=clip_box_four_margin(p,center,extent,1,1,&last,1)&3u;
    if(first<*slack)*slack=first;
    if(last<*slack)*slack=last;
    return (int)(63u&~(a|(b<<4)));
}
static inline int clip_math_box_visible(const ClipMathPlanes *p,const float center[3],const float extent[3])
{
    if(clip_box_four(p,center,extent,0,0))return 0;
    return !(clip_box_four(p,center,extent,1,0)&3u);
}
static inline int clip_math_box_reject_margin(const ClipMathPlanes *p,const float center[3],const float extent[3],float *outside)
{
    if(clip_box_four_margin(p,center,extent,0,0,outside,0))return 0;
    return !(clip_box_four_margin(p,center,extent,1,0,outside,0)&3u);
}
static inline unsigned clip_math_box_guard(const ClipMathPlanes *p,const float center[3],
                                           const float extent[3],unsigned mask)
{
    for(unsigned k=0;k<3;k++)
        if(!isfinite(center[k]) || !isfinite(extent[k]) || extent[k]<0)return mask;
    /* Radius and the absolute-product margin are nonnegative. Overflow or
       NaN in a plane, product, radius or distance makes the strict comparison
       false (infinite distance also has infinite margin): retain clipping. */
    unsigned inside=0;
    if(mask&15u)inside=clip_box_four(p,center,extent,0,1);
    if(mask&48u)inside|=(clip_box_four(p,center,extent,1,1)&3u)<<4;
    return mask&~inside;
}
#endif
