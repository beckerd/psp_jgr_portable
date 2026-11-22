#ifndef JGR_SHADOW_CLIP_H
#define JGR_SHADOW_CLIP_H
#include <string.h>
#include <math.h>
#include <float.h>
#include <stdint.h>
/* Position-only clipping in view space. Use the same conservative NDC
   +/-6 guard as the city renderer: screen X=608..3488, Y=1232..2864.
   Off-screen vertices inside that range need no CPU clipping; scissoring
   bounds fill. Near/far crossings still require clipping and a far cap. */
typedef struct {float p[6][4];float far_center[3];int perspective;} ShadowClip;
static inline void shadow_clip_setup(ShadowClip *c,const float projection[16])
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
    c->perspective=ge[1]==0 && ge[2]==0 && ge[3]==0 && ge[4]==0 &&
        ge[6]==0 && ge[7]==0 && ge[8]==0 && ge[9]==0 &&
        ge[12]==0 && ge[13]==0 && ge[14]==-1 && ge[15]==0;
}
/* Both paths use the same depth range. Reprojected volumes need room
   between their far cap and the GE far plane as the camera moves. */
static inline void shadow_clip_frame_setup(ShadowClip *clip,const float projection[16])
{
    shadow_clip_setup(clip,projection);
    clip->p[5][3]*=.875f;
    clip->far_center[2]*=.875f;
}
/* View-space packets use current_view * inverse(capture_view) at draw time.
   Use the same multiply/add order to check the limits of that replay. */
static inline void shadow_replay_matrix(float base[16],const float camera[16],const float source_view[16])
{
    static const float identity[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    memcpy(base,identity,sizeof identity);
    if(!source_view || !memcmp(camera,source_view,16*sizeof(float)))return;
    for(unsigned r=0;r<3;r++) {
        const float *a=camera+4*r;
        float *row=base+4*r;
        for(unsigned c=0;c<3;c++) {
            const float *b=source_view+4*c;
            row[c]=a[0]*b[0]+a[1]*b[1]+a[2]*b[2];
        }
        row[3]=a[3]-(row[0]*source_view[3]+row[1]*source_view[7]+row[2]*source_view[11]);
    }
}
static inline float shadow_clip_distance(const float p[4],const float v[3])
{return p[0]*v[0]+p[1]*v[1]+p[2]*v[2]+p[3];}
static inline unsigned shadow_clip_code(const ShadowClip *c,const float v[3])
{
    if(c->perspective) {
        /* With w=-z the sides share two scaled coordinates, and both depth
           distances depend only on z. These are the original float32 plane
           equations with their zero terms removed. */
        float x=c->p[0][0]*v[0],y=c->p[2][1]*v[1],z=v[2];
        return (x-z<0) | ((-x-z<0)<<1) | ((y-z<0)<<2) | ((-y-z<0)<<3) |
            ((c->p[4][2]*z+c->p[4][3]<0)<<4) | ((c->p[5][2]*z+c->p[5][3]<0)<<5);
    }
    unsigned code=0;for(unsigned i=0;i<6;i++)if(shadow_clip_distance(c->p[i],v)<0)code|=1u<<i;
    return code;
}
static inline unsigned shadow_clip_polygon(float out[12][3],const float in[12][3],unsigned n,const float distance[12])
{
    unsigned count=0;
    for(unsigned i=0;i<n;i++) {
        unsigned j=i+1==n?0:i+1;
        const float *a=in[i],*b=in[j];float da=distance[i],db=distance[j];
        if(da>=0){memcpy(out[count++],a,12);}
        if((da<0)!=(db<0)) {
            float t=da/(da-db);for(unsigned k=0;k<3;k++)out[count][k]=a[k]+(b[k]-a[k])*t;count++;
        }
    }return count;
}
typedef void (*ShadowClipTriangle)(void *,const float [3][3]);
static inline void shadow_clip_emit(const ShadowClip *c,const float triangle[3][3],unsigned mask,ShadowClipTriangle emit,void *context)
{
    float scratch[2][12][3],distance[12];
    const float (*vertices)[3]=triangle;unsigned n=3,next=0;
    for(unsigned p=0;p<6;p++)if(mask&(1u<<p)) {
        /* An endpoint belongs to two edges: evaluate it once. Preserve
           the original distance/intersection arithmetic and plane order. */
        unsigned outside=0;
        for(unsigned i=0;i<n;i++) {
            distance[i]=shadow_clip_distance(c->p[p],vertices[i]);
            outside+=distance[i]<0;
        }
        if(!outside)continue;
        if(outside==n)return;
        n=shadow_clip_polygon(scratch[next],vertices,n,distance);if(n<3)return;
        /* Read the last output directly; never copy a polygon back. An
           untouched triangle (especially a far cap) needs no scratch. */
        vertices=scratch[next];next^=1;
    }
    emit(context,vertices);
    for(unsigned i=2;i+1<n;i++) {float t[3][3];memcpy(t[0],vertices[0],12);memcpy(t[1],vertices[i],12);memcpy(t[2],vertices[i+1],12);emit(context,t);}
}
static inline void shadow_clip_triangle_codes(const ShadowClip *c,const float triangle[3][3],const unsigned codes[3],ShadowClipTriangle emit,void *context)
{
    unsigned any=codes[0]|codes[1]|codes[2],all=codes[0]&codes[1]&codes[2];
    if(!any){emit(context,triangle);return;}
    /* Z-fail doesn't need a near cap. It DOES need a far cap. Each cut
       edge contributes one oriented triangle to a fan on the far plane.
       Shared internal edges cancel, including nonconvex/multiple shells;
       there is no contour search or per-frame allocation. */
    if((any&32)&&!(all&32)) {
        float cap[3][3],distance[3];memcpy(cap[0],c->far_center,12);
        for(unsigned i=0;i<3;i++)distance[i]=shadow_clip_distance(c->p[5],triangle[i]);
        for(unsigned i=0;i<3;i++) {
            unsigned j=(i+1)%3;
            if((codes[i]&32)==(codes[j]&32))continue;
            float a=distance[i],b=distance[j];
            unsigned edge=(codes[i]&32)?1:2;float t=a/(a-b);
            for(unsigned k=0;k<3;k++)cap[edge][k]=triangle[i][k]+(triangle[j][k]-triangle[i][k])*t;
        }
        shadow_clip_emit(c,cap,15,emit,context);
    }
    if(!all)shadow_clip_emit(c,triangle,any,emit,context);
}
static inline void shadow_clip_triangle(const ShadowClip *c,const float triangle[3][3],ShadowClipTriangle emit,void *context)
{
    unsigned codes[3];for(unsigned i=0;i<3;i++)codes[i]=shadow_clip_code(c,triangle[i]);
    shadow_clip_triangle_codes(c,triangle,codes,emit,context);
}
#endif
