#ifndef JGR_CITY_MESH_REDUCE_H
#define JGR_CITY_MESH_REDUCE_H
#include <math.h>
#include <string.h>
#include "stage.h"

/* Undo adjacent edge bisections, never an arbitrary edge collapse. All
   surviving vertices are original endpoints. Opposite directed shared
   edges establish winding; the removed corner must be their midpoint in
   position, UV and colour. Colour interpolation is exact. The eight-pass
   cap bounds accumulated midpoint error to 8/1024 world units and 8e-6 UV.
   This is load-time work; the ordinary clipper handles the larger faces. */
#define CITY_MESH_PASSES 8u
#define CITY_MESH_EDGE 480.f
static int city_mesh_merge_limits(const JgsVert *v,const unsigned short a[3],
    const unsigned short b[3],unsigned short out[3],double edge_limit,double uv_error)
{
    for(unsigned i=0;i<3;i++)for(unsigned j=0;j<3;j++) {
        unsigned x=a[i],y=a[(i+1)%3],u=a[(i+2)%3],w=b[(j+2)%3];
        if(x!=b[(j+1)%3] || y!=b[j] || u==w || x==y || u==x || u==y || w==x || w==y)continue;
        const JgsVert *l=v+u,*r=v+w;
        for(unsigned side=0;side<2;side++) {
            unsigned m=side ? y:x,c=side ? x:y;const JgsVert *p=v+m;
            double distance[3]={(double)p->x-((double)l->x+r->x)*.5,
                (double)p->y-((double)l->y+r->y)*.5,(double)p->z-((double)l->z+r->z)*.5};
            if(fabs(distance[0])>1./1024 || fabs(distance[1])>1./1024 || fabs(distance[2])>1./1024 ||
               fabs((double)p->u-((double)l->u+r->u)*.5)>uv_error ||
               fabs((double)p->v-((double)l->v+r->v)*.5)>uv_error)continue;
            unsigned channel;
            for(channel=0;channel<32;channel+=8)
                if(2*((p->color>>channel)&255)!=((l->color>>channel)&255)+((r->color>>channel)&255))break;
            if(channel!=32)continue;
            unsigned short t[3]={(unsigned short)u,(unsigned short)(side ? c:w),(unsigned short)(side ? w:c)};
            unsigned edge;
            for(edge=0;edge<3;edge++) {
                const JgsVert *s=v+t[edge],*e=v+t[(edge+1)%3];
                double dx=(double)s->x-e->x,dy=(double)s->y-e->y,dz=(double)s->z-e->z;
                if(dx*dx+dy*dy+dz*dz>edge_limit*edge_limit)break;
            }
            if(edge!=3)continue;
            /* A rounding-tolerant midpoint must not fold a thin face. */
            double normal[3][3];const unsigned short *tri[3]={a,b,t};
            for(unsigned n=0;n<3;n++) {
                const JgsVert *o=v+tri[n][0],*s=v+tri[n][1],*e=v+tri[n][2];
                double sx=(double)s->x-o->x,sy=(double)s->y-o->y,sz=(double)s->z-o->z;
                double ex=(double)e->x-o->x,ey=(double)e->y-o->y,ez=(double)e->z-o->z;
                normal[n][0]=sy*ez-sz*ey;normal[n][1]=sz*ex-sx*ez;normal[n][2]=sx*ey-sy*ex;
            }
            double length=0,d0=0,d1=0;
            for(unsigned k=0;k<3;k++){length+=normal[2][k]*normal[2][k];d0+=normal[0][k]*normal[2][k];d1+=normal[1][k]*normal[2][k];}
            if(length<.01 || d0<=0 || d1<=0)continue;
            memcpy(out,t,sizeof t);return 1;
        }
    }
    return 0;
}
static int city_mesh_merge(const JgsVert *v,const unsigned short a[3],
    const unsigned short b[3],unsigned short out[3])
{return city_mesh_merge_limits(v,a,b,out,CITY_MESH_EDGE,1e-6);}
static unsigned city_mesh_reduce_indices(const JgsVert *v,unsigned nvert,unsigned short *indices,unsigned count)
{
    if(count%3 || !nvert)return count;
    /* Reject the entire batch before its first write. */
    for(unsigned i=0;i<count;i++)if(indices[i]>=nvert)return count;
    for(unsigned i=0;i<nvert;i++)if(!isfinite(v[i].x) || !isfinite(v[i].y) || !isfinite(v[i].z) ||
        !isfinite(v[i].u) || !isfinite(v[i].v))return count;
    for(unsigned pass=0;pass<CITY_MESH_PASSES;pass++) {
        unsigned out=0;
        for(unsigned i=0;i<count;) {
            unsigned short merged[3];
            if(i+6<=count && city_mesh_merge(v,indices+i,indices+i+3,merged)) {
                memcpy(indices+out,merged,sizeof merged);out+=3;i+=6;
            } else {memmove(indices+out,indices+i,3*sizeof *indices);out+=3;i+=3;}
        }
        if(out==count)break;
        count=out;
    }
    return count;
}
/* The remap may live in retired index storage, after the reduced stream.
   Ascending source order makes vertex compaction safe in-place. */
static unsigned city_mesh_compact_vertices(JgsVert *v,unsigned count,unsigned short *indices,
    unsigned nidx,unsigned short *map)
{
    for(unsigned i=0;i<count;i++)map[i]=65535;
    for(unsigned i=0;i<nidx;i++)map[indices[i]]=0;
    unsigned used=0;
    for(unsigned i=0;i<count;i++)if(map[i]!=65535){map[i]=(unsigned short)used;v[used++]=v[i];}
    for(unsigned i=0;i<nidx;i++)indices[i]=map[indices[i]];
    return used;
}
#endif
