#ifndef JGR_OBJECT_GRAFFITI_BOUNDS_H
#define JGR_OBJECT_GRAFFITI_BOUNDS_H
#include "object_graffiti_pose.h"
#include <math.h>
/* Bound the PAINT tree, not the actor body. Rotations preserve length;
   component maxima enclose every interpolated translation/scale key of the
   selected clip. Completed/blended PLAY poses instead use their live TRS.
   Deliberately loose: uncertainty draws through the original renderer. */
static float gfo_vertex_radius(const GfoTemplate *t)
{
    float radius=0;const GfoVertex *v=gfo_vertices(t);
    for(unsigned i=0;i<t->nvertex;i++) {
        const float *p=v[i].pos;
        float r=sqrtf(p[0]*p[0]+p[1]*p[1]+p[2]*p[2]);
        if(!isfinite(r))return INFINITY;
        if(r>radius)radius=r;
    }
    return radius*1.001f+.05f;
}
static float gfo_pose_radius(const GfoTemplate *t,float vertices,const Chars *owner,
                             int motion,const CharPose *pose)
{
    if(!t || !t->nbones || t->nbones>64 || !isfinite(vertices))return INFINITY;
    const JgcBone *bones=gfo_bones(t);const JgcChan *channels=NULL;
    const Chars *keys_owner=owner && owner->motion_owner ? owner->motion_owner:owner;
    if(owner && motion>=0)channels=(const void *)chars_data(keys_owner,owner->motions[motion].chan0);
    float reach[64],scale[64],radius=0;
    for(unsigned b=0;b<t->nbones;b++) {
        const float *p=pose ? pose[b].pos:bones[b].pos,*s=pose ? pose[b].scl:bones[b].scl;
        float extent[3]={fabsf(p[0]),fabsf(p[1]),fabsf(p[2])};
        float largest=1;
        for(unsigned a=0;a<3;a++) {
            if(!isfinite(p[a]) || !isfinite(s[a]))return INFINITY;
            largest=fmaxf(largest,fabsf(s[a]));
        }
        if(channels) {
            const JgcChan *c=channels+b;
            const unsigned count[2]={c->npos,c->nscl},offset[2]={c->off_pos,c->off_scl};
            for(unsigned kind=0;kind<2;kind++)if(count[kind]) {
                const float *key=(const void *)chars_data(keys_owner,keys_owner->h->off_keys+offset[kind]);
                for(unsigned k=0;k<count[kind]*3;k++) {
                    float value=fabsf(key[k]);if(!isfinite(value))return INFINITY;
                    if(kind)largest=fmaxf(largest,value);else extent[k%3]=fmaxf(extent[k%3],value);
                }
            }
        }
        int parent=bones[b].parent;if(parent < -1 || parent>=(int)b)return INFINITY;
        float ps=parent<0 ? 1:scale[parent];
        scale[b]=ps*largest*1.0001f;
        reach[b]=(parent<0 ? 0:reach[parent])+ps*sqrtf(extent[0]*extent[0]+extent[1]*extent[1]+extent[2]*extent[2])*1.0001f+.01f;
        float bound=reach[b]+scale[b]*vertices;
        if(!isfinite(bound))return INFINITY;
        radius=fmaxf(radius,bound);
    }
    return radius*1.001f+.05f;
}
static int gfo_bound_visible(float radius,const float root[16],const float planes[6][4])
{
    if(!planes || !isfinite(radius) || radius<0 || root[12]!=0 || root[13]!=0 || root[14]!=0 || root[15]!=1)return 1;
    float extent[3];
    for(unsigned a=0;a<3;a++) {
        const float *m=root+a*4;
        for(unsigned k=0;k<4;k++)if(!isfinite(m[k]))return 1;
        extent[a]=radius*(fabsf(m[0])+fabsf(m[1])+fabsf(m[2]))+.1f;
        if(!isfinite(extent[a]))return 1;
    }
    for(unsigned p=0;p<6;p++)for(unsigned k=0;k<4;k++)if(!isfinite(planes[p][k]))return 1;
    for(unsigned p=0;p<6;p++) {
        const float *q=planes[p];float d=q[3],pad=.1f+fabsf(q[3])*1e-5f;
        for(unsigned a=0;a<3;a++) {
            float center=q[a]*root[a*4+3],r=fabsf(q[a])*extent[a];
            d+=center+r;pad+=(fabsf(center)+r)*1e-5f;
        }
        if(isfinite(d) && isfinite(pad) && d < -pad)return 0;
    }
    return 1;
}
#endif
