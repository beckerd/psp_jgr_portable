#ifndef NPC_VISIBILITY_H
#define NPC_VISIBILITY_H
#include <math.h>

/* Source street-person view/fade policy: 089b78, 08b608, 0c9d50, 08a2c0.
   PSP distance budget: opaque through 150, fade to zero at 200 (source
   used 170/300). Coordinates are camera-local, positive Z forward; all
   distance thresholds retain the source FOV scaling. */
typedef struct { float near_fade,far_fade,far_clip,cone_tan,cone_inverse_cos,x_scale; } NpcVisibility;
static inline NpcVisibility npc_visibility_params(int fov,float (*sine)(int))
{
    if(fov<=0 || fov>=32768)fov=0x3555;
    float scale=fov==0x3555 ? 1.f:13653.f/(float)fov;
    int angle=(int)((float)(fov>>1)*1.2f); /* 0c9d08: truncate AFTER multiplying */
    float inverse=1.f/sine(angle+16384);
    return (NpcVisibility){20.f*scale,150.f*scale,200.f*scale,sine(angle)*inverse,inverse,1.f};
}
static inline void npc_visibility_aspect(NpcVisibility *v,float aspect)
{
    /* The source cone surrounds a 640x480 viewport. main preserves its
       vertical lens on PSP, exposing more horizontal space at 480x272.
       Test that extra space in source screen coordinates; using the old
       circular cone directly clips people inside the widescreen edges.
       Keep depth/fade and the original 4:3 policy unchanged. */
    v->x_scale=isfinite(aspect) && aspect>4.f/3.f ? (4.f/3.f)/aspect:1.f;
}
/* 0c9d50 tests an actor-local sphere in camera space. Its depth also
   selects the model and material fade in the owner's draw callback. */
static inline int npc_sphere_depth(const NpcVisibility *lens,const float view[16],const float root[16],
                                   const float centre[3],float radius,float *depth)
{
    float p[3];
    for(int k=0;k<3;k++)p[k]=root[k*4]*centre[0]+root[k*4+1]*centre[1]+root[k*4+2]*centre[2]+root[k*4+3];
    *depth=-(view[8]*p[0]+view[9]*p[1]+view[10]*p[2]+view[11]);
    if(*depth < -radius)return 0;
    float reach=*depth*lens->cone_tan+radius/lens->cone_inverse_cos;
    float x=(view[0]*p[0]+view[1]*p[1]+view[2]*p[2]+view[3])*lens->x_scale;
    float y=view[4]*p[0]+view[5]*p[1]+view[6]*p[2]+view[7];
    return reach>=0.f && x*x+y*y<=reach*reach;
}
static inline int npc_visibility_class(const NpcVisibility *v,float x,float y,float depth)
{
    if(depth < -8.f || depth > v->far_clip)return 0;
    x*=v->x_scale;
    if((sqrtf(x*x+y*y)-depth*v->cone_tan)*v->cone_inverse_cos>8.f)return 0;
    return depth<=v->near_fade ? 1:depth<v->far_fade ? 2:3;
}
static inline float npc_visibility_opacity(const NpcVisibility *v,int mode,float depth)
{
    if(!mode)return 0.f;
    if(mode==2)return 1.f;
    /* Source writes negative sqrt to Ninja's additive material alpha. */
    float fade=mode==1 ? 1.f-depth/v->near_fade:
        (depth-v->far_fade)/(v->far_clip-v->far_fade);
    if(fade<=0.f)return 1.f;
    if(fade>=1.f)return 0.f;
    return 1.f-sqrtf(fade);
}
/* 019cfc passes the PLAY origin, a radius of 25 and a fixed depth of
   1,000 to 0c9d50. Compare the cone's squared radius before posing the mesh. */
static inline float chase_rival_opacity(float x,float y,float depth,float cone_tan,float cone_padding)
{
    if(depth < -25.f || depth >= 1000.f)return 0.f;
    float reach=depth*cone_tan+cone_padding;
    if(reach<0.f || x*x+y*y>reach*reach)return 0.f;
    return depth<=750.f ? 1.f:(1000.f-depth)/250.f;
}
/* 019cfc always selects the reduced body for a gang chase. Race rivals
   keep their roster body through 500, then use their alternate PLAY root.
   Race banks hold ordinary far, spray far, and spray near in that order. */
static inline int rival_body_row(int gang,float depth,int spray)
{
    if(gang)return 0;
    if(depth>500.f)return spray ? 1:0;
    return spray ? 2:-1;
}
static inline int rival_body_skin(unsigned slot,unsigned textures)
{
    /* The masked gang's common sheet is slot 1, between its first and
       second member sheets in GBIX order. */
    return (int)slot + (slot>0 && textures==4);
}
/* 06dd7c actor gate on the camera depth of the source bound centre: 0 hidden
   beyond far, 1 detailed model below near, 2 low model up to fade, 3 low
   model with (fade-depth)/(far-fade) written to the additive material alpha,
   a linear fade that reaches invisible at far. near==fade==far expresses a
   0c9d50 hard cut. The caller handles the camera cone before this test. */
static inline int source_fade_class(float depth,float near,float fade,float far)
{
    if(!isfinite(depth) || depth>far)return 0;
    return depth<near ? 1:depth<fade ? 2:3;
}
static inline float source_fade_opacity(int mode,float depth,float fade,float far)
{
    if(!mode)return 0.f;
    if(mode<3 || !(far>fade))return 1.f;
    float t=(depth-fade)/(far-fade);
    return t<=0.f ? 1.f:t>=1.f ? 0.f:1.f-t;
}
#endif
