#ifndef JGR_NATIVE_MESH_MERGE_H
#define JGR_NATIVE_MESH_MERGE_H
#include <math.h>
#include <string.h>
#include "stage.h"
/* Reverse depth-first longest-edge bisections, including the converter's
   floor-rounded colour midpoints. All surviving attributes are existing
   endpoints. Position/UV allowances cover float packing; no interpolation
   or arbitrary edge collapse is performed here. */
typedef struct {JgsVert v[3];} NativeTriangle;
static int native_mesh_merge_indices(const JgsVert *v,const unsigned short a[3],
    const unsigned short b[3],unsigned short out[3])
{
    for(unsigned i=0;i<3;i++)for(unsigned j=0;j<3;j++) {
        unsigned x=a[i],y=a[(i+1)%3],u=a[(i+2)%3],w=b[(j+2)%3];
        if(x!=b[(j+1)%3] || y!=b[j] || u==w || u==x || u==y || w==x || w==y)continue;
        const JgsVert *l=v+u,*r=v+w;
        for(unsigned side=0;side<2;side++) {
            unsigned m=side ? y:x,c=side ? x:y;const JgsVert *p=v+m;
            float distance[3]={(float)p->x-((float)l->x+r->x)*.5f,
                (float)p->y-((float)l->y+r->y)*.5f,(float)p->z-((float)l->z+r->z)*.5f};
            if(fabsf(distance[0])>1.f/1024.f || fabsf(distance[1])>1.f/1024.f || fabsf(distance[2])>1.f/1024.f ||
               fabsf((float)p->u-((float)l->u+r->u)*.5f)>1e-5f ||
               fabsf((float)p->v-((float)l->v+r->v)*.5f)>1e-5f)continue;
            unsigned channel;
            for(channel=0;channel<32;channel+=8)
                if(((p->color>>channel)&255)!=(((l->color>>channel)&255)+((r->color>>channel)&255))/2)break;
            if(channel!=32)continue;
            unsigned short t[3]={(unsigned short)u,(unsigned short)(side ? c:w),(unsigned short)(side ? w:c)};
            double ex=(double)l->x-r->x,ey=(double)l->y-r->y,ez=(double)l->z-r->z;
            double bisected=ex*ex+ey*ey+ez*ez;int longest=1;
            /* Keep edge ranking in double: rounded float squared lengths
               can reverse near ties and strand a subdivision. Midpoint and
               winding work use the PSP's single-precision FPU. */
            for(unsigned k=0;k<3;k++) {
                const JgsVert *aa=v+t[k],*bb=v+t[(k+1)%3];
                double dx=(double)aa->x-bb->x,dy=(double)aa->y-bb->y,dz=(double)aa->z-bb->z;
                if(dx*dx+dy*dy+dz*dz>bisected+1.)longest=0;
            }
            if(!longest || bisected<=14400.)continue;
            /* A rounding-tolerant midpoint must not fold a thin face. */
            float normal[3][3];const unsigned short *tri[3]={a,b,t};
            for(unsigned n=0;n<3;n++) {
                const JgsVert *o=v+tri[n][0],*s=v+tri[n][1],*e=v+tri[n][2];
                float sx=(float)s->x-o->x,sy=(float)s->y-o->y,sz=(float)s->z-o->z;
                float ex=(float)e->x-o->x,ey=(float)e->y-o->y,ez=(float)e->z-o->z;
                normal[n][0]=sy*ez-sz*ey;normal[n][1]=sz*ex-sx*ez;normal[n][2]=sx*ey-sy*ex;
            }
            float length=0,d0=0,d1=0;
            for(unsigned k=0;k<3;k++){length+=normal[2][k]*normal[2][k];d0+=normal[0][k]*normal[2][k];d1+=normal[1][k]*normal[2][k];}
            if(length<.01f) {
                /* Original strip connectors can be degenerate. They may
                   only join other degenerate children, above 120 units. */
                float l0=0,l1=0;
                for(unsigned k=0;k<3;k++){l0+=normal[0][k]*normal[0][k];l1+=normal[1][k]*normal[1][k];}
                if(l0>=.01f || l1>=.01f)continue;
            } else if(d0<=0 || d1<=0)continue;
            memcpy(out,t,sizeof t);return 1;
        }
    }
    return 0;
}

static int native_mesh_merge(const NativeTriangle *a,const NativeTriangle *b,NativeTriangle *out)
{
    JgsVert v[6];unsigned short indices[6]={0,1,2,3,4,5},merged[3];
    memcpy(v,a->v,sizeof a->v);memcpy(v+3,b->v,sizeof b->v);
    for(unsigned i=0;i<6;i++)for(unsigned j=0;j<i;j++)
        if(!memcmp(v+i,v+j,sizeof *v)){indices[i]=indices[j];break;}
    if(!native_mesh_merge_indices(v,indices,indices+3,merged))return 0;
    for(unsigned i=0;i<3;i++)out->v[i]=v[merged[i]];
    return 1;
}
#endif
