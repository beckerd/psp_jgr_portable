/* Frozen 7c4d0f2 clipper: exact triangle/cap and raster reference. */
#ifndef JGR_SHADOW_CLIP_REFERENCE_H
#define JGR_SHADOW_CLIP_REFERENCE_H
#include <string.h>
#include <math.h>
#include <float.h>
#include <stdint.h>
/* Position-only clipping in view space. Use the same conservative NDC
   +/-6 guard as the city renderer: screen X=608..3488, Y=1232..2864.
   Off-screen vertices inside that range need no CPU clipping; scissoring
   bounds fill. Near/far crossings still require clipping and a far cap. */
typedef ShadowClip ReferenceShadowClip;
static inline void reference_shadow_clip_setup(ReferenceShadowClip *c,const float projection[16])
{
    /* GU matrix commands retain only float24. A float32 far plane can lie
       behind the GE's plane by several whole depth units, even when its
       CPU equation says it is exactly on the boundary. */
    float ge[16];for(unsigned i=0;i<16;i++){uint32_t bits;memcpy(&bits,projection+i,4);bits&=0xffffff00u;memcpy(ge+i,&bits,4);}
    for(unsigned i=0;i<6;i++)for(unsigned k=0;k<4;k++)
        c->p[i][k]=ge[12+k]+((i&1)?-1.f:1.f)*(i<4?1.f/6.f:1.f)*ge[(i/2)*4+k];
    /* The GE can round an exact far cap to negative 16-bit screen Z and
       discard it. Keep its projected depth a tiny positive fraction of a
       depth unit; this is below one quantized depth step. */
    for(unsigned k=0;k<4;k++)c->p[5][k]=(1.f-8.f*FLT_EPSILON)*ge[12+k]-ge[8+k];
    c->far_center[0]=c->far_center[1]=0;
    c->far_center[2]=-c->p[5][3]/c->p[5][2];
}
static inline float reference_shadow_clip_distance(const float p[4],const float v[3])
{return p[0]*v[0]+p[1]*v[1]+p[2]*v[2]+p[3];}
static inline unsigned reference_shadow_clip_code(const ReferenceShadowClip *c,const float v[3])
{
    unsigned code=0;for(unsigned i=0;i<6;i++)if(reference_shadow_clip_distance(c->p[i],v)<0)code|=1u<<i;
    return code;
}
static inline unsigned reference_shadow_clip_polygon(float out[12][3],const float in[12][3],unsigned n,const float plane[4])
{
    unsigned count=0;
    for(unsigned i=0;i<n;i++) {
        const float *a=in[i],*b=in[(i+1)%n];float da=reference_shadow_clip_distance(plane,a),db=reference_shadow_clip_distance(plane,b);
        if(da>=0){memcpy(out[count++],a,12);}
        if((da<0)!=(db<0)) {
            float t=da/(da-db);for(unsigned k=0;k<3;k++)out[count][k]=a[k]+(b[k]-a[k])*t;count++;
        }
    }return count;
}
typedef void (*ReferenceShadowClipTriangle)(void *,const float [3][3]);
static inline void reference_shadow_clip_emit(const ReferenceShadowClip *c,const float triangle[3][3],unsigned mask,ReferenceShadowClipTriangle emit,void *context)
{
    float a[12][3],b[12][3];unsigned n=3;memcpy(a,triangle,36);
    for(unsigned p=0;p<6;p++)if(mask&(1u<<p)) {
        n=reference_shadow_clip_polygon(b,a,n,c->p[p]);if(n<3)return;memcpy(a,b,n*12);
    }
    for(unsigned i=1;i+1<n;i++) {float t[3][3];memcpy(t[0],a[0],12);memcpy(t[1],a[i],12);memcpy(t[2],a[i+1],12);emit(context,t);}
}
static inline void reference_shadow_clip_triangle_codes(const ReferenceShadowClip *c,const float triangle[3][3],const unsigned codes[3],ReferenceShadowClipTriangle emit,void *context)
{
    unsigned any=codes[0]|codes[1]|codes[2],all=codes[0]&codes[1]&codes[2];
    if(!any){emit(context,triangle);return;}
    /* Z-fail doesn't need a near cap. It DOES need a far cap. Each cut
       edge contributes one oriented triangle to a fan on the far plane.
       Shared internal edges cancel, including nonconvex/multiple shells;
       there is no contour search or per-frame allocation. */
    if((any&32)&&!(all&32)) {
        float cap[3][3];memcpy(cap[0],c->far_center,12);
        for(unsigned i=0;i<3;i++) {
            unsigned j=(i+1)%3;
            if((codes[i]&32)==(codes[j]&32))continue;
            float a=reference_shadow_clip_distance(c->p[5],triangle[i]),b=reference_shadow_clip_distance(c->p[5],triangle[j]);
            unsigned edge=(codes[i]&32)?1:2;float t=a/(a-b);
            for(unsigned k=0;k<3;k++)cap[edge][k]=triangle[i][k]+(triangle[j][k]-triangle[i][k])*t;
        }
        reference_shadow_clip_emit(c,cap,15,emit,context);
    }
    if(!all)reference_shadow_clip_emit(c,triangle,any,emit,context);
}
static inline void reference_shadow_clip_triangle(const ReferenceShadowClip *c,const float triangle[3][3],ReferenceShadowClipTriangle emit,void *context)
{
    unsigned codes[3];for(unsigned i=0;i<3;i++)codes[i]=reference_shadow_clip_code(c,triangle[i]);
    reference_shadow_clip_triangle_codes(c,triangle,codes,emit,context);
}
#endif
