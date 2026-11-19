#ifndef JGR_SKYCLIP_H
#define JGR_SKYCLIP_H
#include "stage.h"
#include "clip_math.h"
#include "vfpu_profile.h"
#include <math.h>
#include <string.h>
/* PSP submission adapter, NOT source scenery changes. Huge background
   triangles can exceed the GE's screen-coordinate range. Clip them before
   submission, retaining world positions and perspective-correct UVs. */
/* Symmetric perspective side planes are W+X,W-X and W+Y,W-Y, with
   a common normalization inside each pair. 2*left+right = 3*W+X.
   A side-crossing vertex within this guard still fits comfortably in
   the GE coordinate range. Near/far and nonfinite vertices require the
   full clipper. Keep the viewport outcode for trivial rejection. */
static inline unsigned skyclip_vertex_code(const JgsVert *v,const float planes[6][4])
{
    unsigned code=0;float sides[4];
    for(unsigned p=0;p<6;p++){
        const float *q=planes[p];
        float d=q[0]*v->x+q[1]*v->y+q[2]*v->z+q[3];
        if(!isfinite(d))return 64;
        if(d<0)code|=1u<<p;
        if(p<4)sides[p]=d;
    }
    for(unsigned bits=code&15;bits;bits&=bits-1){
        unsigned p=(unsigned)__builtin_ctz(bits);
        if(2.f*sides[p]+sides[p^1u]<0.f)return code|128u;
    }
    return code;
}
static inline int skyclip_needs_cut(unsigned any,unsigned flags,const JgsVert *a,const JgsVert *b,const JgsVert *c)
{
    /* The GE interpolates vertex colour in screen space. Keep the authored
       gradient's clipped endpoints when colours differ. Destination-alpha
       masks also depend on the exact rasterized coverage of earlier faces. */
    unsigned src=(flags>>5)&7u,dst=(flags>>8)&7u;
    int destination_alpha=(flags&17u)==17u && (src>=6 || dst>=6);
    return any && ((any&~15u) || destination_alpha || a->color!=b->color || a->color!=c->color);
}
static inline int skyclip_triangle_masked_inner(const JgsVert input[3],const float planes[6][4],unsigned mask,JgsVert output[27],unsigned *vectors)
{
    JgsVert storage[2][12],*a=storage[0],*b=storage[1];int n=3;memcpy(a,input,3*sizeof *a);
    for(int p=0;p<6 && n;p++) {
        if(!(mask&(1u<<p)))continue;
        int count=0;const float *plane=planes[p];
        float distance[12] __attribute__((aligned(16)));
        *vectors+=((unsigned)n+3)/4;
        /* The VFPU reads position lanes rounded up to four vertices.
           Initialize only those padding positions, not an entire polygon
           (including unused colours/UVs) for every triangle. */
#if CLIP_MATH_VFPU
        for(unsigned i=(unsigned)n;i<((unsigned)n+3u)/4u*4u;i++)a[i].x=a[i].y=a[i].z=0.f;
#endif
        clip_math_polygon_distances(a,(unsigned)n,plane,distance);
        unsigned outside=0;
        for(int i=0;i<n;i++){if(!isfinite(distance[i]))return 0;outside+=distance[i]<0;}
        /* Accepted planes cannot change any vertex bytes. Rejected planes
           have no output. Avoid copying the entire polygon in either case. */
        if(!outside)continue;
        if(outside==(unsigned)n)return 0;
        for(int i=0;i<n;i++) {
            const JgsVert *v=a+i,*w=a+(i+1)%n;
            float d=distance[i],e=distance[(i+1)%n];
            if(d>=0){if(count>=12)return 0;b[count++]=*v;}
            /* A vertex exactly on the plane was already emitted by its
               incident edge. A second copy makes a zero-area fan face. */
            if((d>0 && e<0) || (d<0 && e>0)) {
                if(count>=12)return 0;
                float t=d/(d-e);JgsVert *q=b+count++;
                q->x=v->x+t*(w->x-v->x);q->y=v->y+t*(w->y-v->y);q->z=v->z+t*(w->z-v->z);
                q->u=v->u+t*(w->u-v->u);q->v=v->v+t*(w->v-v->v);
                if(v->color==w->color)q->color=v->color;
                else {
                    q->color=0;
                    for(int k=0;k<32;k+=8){float c=(v->color>>k)&255;
                        q->color|=(unsigned)(c+t*((float)((w->color>>k)&255)-c)+.5f)<<k;}
                }
            }
        }
        JgsVert *swap=a;a=b;b=swap;n=count;
    }
    if(n>11)return 0;
    int count=0;for(int i=1;i+1<n;i++){output[count++]=a[0];output[count++]=a[i];output[count++]=a[i+1];}
    return count;
}
static inline int skyclip_triangle_inner(const JgsVert input[3],const float planes[6][4],JgsVert output[27],unsigned *vectors)
{return skyclip_triangle_masked_inner(input,planes,63,output,vectors);}
static inline int skyclip_triangle(const JgsVert input[3],const float planes[6][4],JgsVert output[27])
{
    unsigned vectors=0,stamp=vfpu_profile_clip_begin();
#if CLIP_MATH_VFPU
    RenderMathState state;render_math_begin(&state);
#endif
    int count=skyclip_triangle_inner(input,planes,output,&vectors);
#if CLIP_MATH_VFPU
    render_math_end(&state);
#endif
    vfpu_profile_clip_end(stamp,vectors);return count;
}
#endif
