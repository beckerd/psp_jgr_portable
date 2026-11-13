#ifndef JGR_SHADOW_TOPOLOGY_H
#define JGR_SHADOW_TOPOLOGY_H
#include "source_shadow.h"
/* Runtime counterpart of source_shadow_volume for load-validated, decoded
   triangles. Preserve source face order, active adjacency and reversed back
   edges exactly; do not assume a manifold mesh or remove degenerates. */
static inline int shadow_topology_volume(const float (*v)[3],unsigned n,
    const unsigned char (*triangles)[3],unsigned count,const float light[3],
    float length,float (*volume)[3],uint16_t *out,unsigned capacity)
{
    uint32_t adjacent[32]={0};uint16_t back[192];unsigned nb=0,used=0;
    if(!isfinite(length))return -1;
    for(unsigned k=0;k<3;k++)if(!isfinite(light[k]))return -1;
    for(unsigned j=0;j<n;j++)for(unsigned k=0;k<3;k++)if(!isfinite(v[j][k]))return -1;
    if(!source_shadow_prepare(v,n,light,length,volume))return 0;
    v=(const float (*)[3])volume;
    for(unsigned t=0;t<count;t++) {
        unsigned a=triangles[t][0],b=triangles[t][1],c=triangles[t][2];
        float ab[3],bc[3],normal[3];
        for(unsigned k=0;k<3;k++){ab[k]=v[b][k]-v[a][k];bc[k]=v[c][k]-v[b][k];}
        normal[0]=ab[1]*bc[2]-ab[2]*bc[1];normal[1]=ab[2]*bc[0]-ab[0]*bc[2];normal[2]=ab[0]*bc[1]-ab[1]*bc[0];
        if(source_shadow_facing(normal,light)) {
            if(capacity-used<6)return -1;
            out[used++]=a;out[used++]=b;out[used++]=c;
            out[used++]=c+n;out[used++]=b+n;out[used++]=a+n;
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
#endif
