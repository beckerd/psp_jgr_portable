#ifndef JGR_SHADOW_TOPOLOGY_H
#define JGR_SHADOW_TOPOLOGY_H
#include "source_shadow.h"
/* Runtime counterpart of source_shadow_volume for load-validated, decoded
   triangles. Preserve source face order, active adjacency and reversed back
   edges exactly; do not assume a manifold mesh or remove degenerates. */
static inline int shadow_topology_volume_bindings(const float (*v)[3],unsigned n,
    const unsigned char (*triangles)[3],const float (*normals)[3],unsigned count,const float local_light[3],
    const unsigned char *normal_bones,const float (*bone_lights)[3],const float light[3],
    float length,float (*volume)[3],uint16_t *out,unsigned capacity,int omit_far_cap)
{
    uint32_t adjacent[32]={0};uint16_t back[192];unsigned nb=0,used=0;
    if(!isfinite(length))return -1;
    for(unsigned k=0;k<3;k++)if(!isfinite(light[k]))return -1;
    for(unsigned j=0;j<n;j++)for(unsigned k=0;k<3;k++)if(!isfinite(v[j][k]))return -1;
    if(!source_shadow_prepare(v,n,light,length,volume))return 0;
    v=(const float (*)[3])volume;
    for(unsigned t=0;t<count;t++) {
        unsigned a=triangles[t][0],b=triangles[t][1],c=triangles[t][2];
        int facing=-1;
        if(normals && (!normal_bones || normal_bones[t]!=255)) {
            const float *l=normal_bones?bone_lights[normal_bones[t]]:local_light;
            float x=normals[t][0]*l[0],y=normals[t][1]*l[1],z=normals[t][2]*l[2];
            float dot=(y+z)+x,margin=(fabsf(x)+fabsf(y)+fabsf(z))*1e-4f+FLT_MIN;
            if(isfinite(dot) && fabsf(dot)>margin)facing=dot<0;
        }
        /* Near-plane deformation and nearly edge-on/degenerate faces use
           the original transformed-face test, retaining source adjacency. */
        if(facing<0) {
            float ab[3],bc[3],normal[3];
            for(unsigned k=0;k<3;k++){ab[k]=v[b][k]-v[a][k];bc[k]=v[c][k]-v[b][k];}
            normal[0]=ab[1]*bc[2]-ab[2]*bc[1];normal[1]=ab[2]*bc[0]-ab[0]*bc[2];normal[2]=ab[0]*bc[1]-ab[1]*bc[0];
            facing=source_shadow_facing(normal,light);
        }
        if(facing) {
            if(capacity-used<6)return -1;
            out[used++]=a;out[used++]=b;out[used++]=c;
            if(!omit_far_cap){out[used++]=c+n;out[used++]=b+n;out[used++]=a+n;}
            adjacent[a]|=(1u<<b)|(1u<<c);adjacent[b]|=(1u<<a)|(1u<<c);adjacent[c]|=(1u<<a)|(1u<<b);
        }else {if(nb>=192)return -1;back[nb++]=(uint16_t)t;}
    }
    for(unsigned j=0;j<nb;j++) {
        const unsigned char *face=triangles[back[j]];
        for(unsigned k=0;k<3;k++) {
            unsigned a=face[2-k],b=face[k==2?2:1-k];
            if(!(adjacent[a]&(1u<<b)))continue;
            if(capacity-used<6)return -1;
            out[used++]=a;out[used++]=b+n;out[used++]=b;
            out[used++]=a;out[used++]=a+n;out[used++]=b+n;
        }
    }
    return (int)used;
}
/* Single-bone callers retain the original normal/light evaluation. A merged
   proxy supplies per-face bindings; bridges use transformed-face normals. */
static inline int shadow_topology_volume_normals(const float (*v)[3],unsigned n,
    const unsigned char (*triangles)[3],const float (*normals)[3],unsigned count,const float local_light[3],const float light[3],
    float length,float (*volume)[3],uint16_t *out,unsigned capacity)
{return shadow_topology_volume_bindings(v,n,triangles,normals,count,local_light,NULL,NULL,light,length,volume,out,capacity,0);}
static inline int shadow_topology_volume(const float (*v)[3],unsigned n,
    const unsigned char (*triangles)[3],unsigned count,const float light[3],
    float length,float (*volume)[3],uint16_t *out,unsigned capacity)
{return shadow_topology_volume_normals(v,n,triangles,NULL,count,NULL,light,length,volume,out,capacity);}
#endif
