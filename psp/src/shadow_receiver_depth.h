#ifndef JGR_SHADOW_RECEIVER_DEPTH_H
#define JGR_SHADOW_RECEIVER_DEPTH_H
#include <math.h>
#include <stdint.h>

typedef struct {
    int16_t rect[4];
    float far_guard;
    unsigned uncertain;
} ShadowReceiverDepth;

/* GE screen depth is proportional to lens[3]/w. Leave four depth steps
   on either side so the whole volume strictly fails the receiver's test,
   including quantization at distant actors and interpolation roundoff. */
static inline float shadow_receiver_far_guard(float depth,float depth_scale)
{
    float denominator=8191.f*fabsf(depth_scale)-depth;
    return denominator>1.f ? depth+5.f+depth*.015f+depth*depth/denominator:INFINITY;
}

/* Vertices are already in the capture camera. Bound the replay transform
   in the same float24 view supplied to the GE. The absolute-value margin
   covers rounding of both endpoints and the affine dot products. */
static inline int shadow_receiver_range(ShadowReceiverDepth *actors,unsigned count,const int16_t box[2][3],
                                        const float view[16],const float lens[4],int closed)
{
    if(!count)return 1;
    if(!box || box[0][0]>=box[1][0]) {
        for(unsigned i=0;i<count;i++)actors[i].uncertain=1;
        return 1;
    }
    float low[3],high[3];
    for(unsigned axis=0;axis<3;axis++) {
        float a=view[axis*4+3],b=a,scale=fabsf(a);
        for(unsigned k=0;k<3;k++) {
            float c=view[axis*4+k],l=c*box[c<0.f][k],h=c*box[c>=0.f][k];
            a+=l;b+=h;scale+=fabsf(l)+fabsf(h);
        }
        float margin=1.f+.0005f*scale;
        low[axis]=a-margin;high[axis]=b+margin;
    }
    float near=-high[2],far=-low[2],rect[4]={0,0,480,272};
    if(near>1.f && isfinite(far)) {
        float x0=low[0]/(low[0]<0.f?near:far),x1=high[0]/(high[0]>0.f?near:far);
        float y0=low[1]/(low[1]<0.f?near:far),y1=high[1]/(high[1]>0.f?near:far);
        rect[0]=240.f+240.f*lens[0]*x0-5.f;rect[2]=240.f+240.f*lens[0]*x1+5.f;
        rect[1]=136.f-136.f*lens[1]*y1-5.f;rect[3]=136.f-136.f*lens[1]*y0+5.f;
        /* Every original vertex must remain inside the GE's depth range
           and large screen guard. Clipping can open a projected shell. */
        float z0=-lens[2]+lens[3]/near,z1=-lens[2]+lens[3]/far;
        closed=closed && fabsf(z0)<.9999f && fabsf(z1)<.9999f &&
            rect[0]>-1152.f && rect[2]<1632.f && rect[1]>-652.f && rect[3]<924.f;
    }else closed=0;
    int draw=0;
    for(unsigned i=0;i<count;i++) {
        ShadowReceiverDepth *r=actors+i;
        if(rect[0]>r->rect[2] || rect[2]<r->rect[0] ||
           rect[1]>r->rect[3] || rect[3]<r->rect[1])continue;
        /* At a marked pixel the stencil starts at 192. With all faces
           behind it, a closed projected mesh has equal counts in each
           winding. At <=126 triangles there can be at most 63 increments,
           followed by the same decrements. Both restore 192 exactly.
           An earlier uncertain draw voids that guarantee for this actor. */
        if(closed && !r->uncertain && near>r->far_guard)continue;
        r->uncertain=1;
        draw=1;
    }
    return draw;
}
#endif
