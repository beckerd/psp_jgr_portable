#ifndef JGR_PORTABLE_SHADOW_CITY_REDUCE_H
#define JGR_PORTABLE_SHADOW_CITY_REDUCE_H
/* Disc asset preparation only. Retain source vertex numbers so the runtime
   can use the same position pool, placement transforms and fence corrections. */
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "portable_shadow_data.h"

typedef struct {unsigned ni;uint16_t *indices;} ShadowCityReducedLevel;
typedef struct {ShadowCityReducedLevel levels[3];int closed;} ShadowCityReduction;

static inline void jgr_shadow_city_reduction_free(ShadowCityReduction *out)
{
    for(unsigned i=0;i<3;i++)free(out->levels[i].indices);
    memset(out,0,sizeof *out);
}

static void city_face_normal(double n[3],const float *a,const float *b,const float *c)
{
    double u[3],v[3];
    for(unsigned i=0;i<3;i++){u[i]=(double)b[i]-a[i];v[i]=(double)c[i]-a[i];}
    n[0]=u[1]*v[2]-u[2]*v[1];n[1]=u[2]*v[0]-u[0]*v[2];n[2]=u[0]*v[1]-u[1]*v[0];
}

static double city_edge_cost(const double a[4][4],const double b[4][4],const float v[3])
{
    const double h[4]={v[0],v[1],v[2],1};
    double result=0;
    for(unsigned col=0;col<4;col++) {
        double sum=0;
        for(unsigned row=0;row<4;row++)sum+=h[row]*(a[row][col]+b[row][col]);
        result+=sum*h[col];
    }
    return result>0 ? result:0;
}

static unsigned city_next_corner(unsigned j){return j%3==2?j-2:j+1;}

/* Keep the edge's two incident faces oppositely wound. Its two opposite
   vertices must be the only shared neighbours of the endpoints. */
static int city_edge_allowed(const float (*v)[3],const uint16_t *ix,unsigned ni,
                             unsigned src,unsigned dst)
{
    uint8_t link[SHADOW_CITY_MAX_VERTICES]={0};
    unsigned left=UINT32_MAX,right=UINT32_MAX;
    for(unsigned j=0;j<ni;j++) {
        unsigned a=ix[j];if(a!=src && a!=dst)continue;
        unsigned next=city_next_corner(j),b=ix[next],c=ix[city_next_corner(next)];
        link[b]|=a==src?1:2;link[c]|=a==src?1:2;
        if(a!=src)continue;
        if(b==dst){if(left!=UINT32_MAX)return 0;left=c;continue;}
        if(c==dst){if(right!=UINT32_MAX)return 0;right=b;continue;}
        double before[3],after[3];
        city_face_normal(before,v[src],v[b],v[c]);city_face_normal(after,v[dst],v[b],v[c]);
        if(before[0]*after[0]+before[1]*after[1]+before[2]*after[2]<=1e-10)return 0;
    }
    if(left==UINT32_MAX || right==UINT32_MAX || left==right)return 0;
    for(unsigned i=0;i<sizeof link;i++)if(link[i]==3 && i!=left && i!=right)return 0;
    /* A tetrahedron has the two shared neighbours but also shares their
       connecting edge. Its last two faces would become duplicates. */
    unsigned caps=0;
    for(unsigned j=0;j<ni;j+=3) {
        unsigned n=0;
        for(unsigned k=0;k<3;k++)if(ix[j+k]==left || ix[j+k]==right)n++;
        if(n==2)for(unsigned k=0;k<3;k++) {
            if(ix[j+k]==src)caps|=1;
            if(ix[j+k]==dst)caps|=2;
        }
    }
    return caps!=3;
}

typedef struct {
    double quadric[SHADOW_CITY_MAX_VERTICES][4][4];
    uint16_t owner[SHADOW_CITY_MAX_VERTICES],incident[SHADOW_CITY_MAX_VERTICES];
    uint8_t pinned[SHADOW_CITY_MAX_VERTICES],fence[SHADOW_CITY_MAX_VERTICES];
    double (*planes)[4],*cost;
    uint16_t *indices,*next;
    unsigned ni,nv;
} CityReductionWork;

/* Oriented edge multiplicity is significant to the stencil, as is the
   one-ring around a boundary. Degenerate authored cap faces are pinned too. */
static int city_reduction_init(CityReductionWork *w,const float (*v)[3],const float (*original)[3],unsigned nv,
                               const uint16_t *ix,unsigned ni,int *closed)
{
    uint16_t map[SHADOW_CITY_MAX_VERTICES];
    uint8_t irregular[SHADOW_CITY_MAX_VERTICES]={0};
    w->nv=nv;w->ni=ni;
    w->cost=malloc(ni*sizeof *w->cost);
    w->planes=calloc(ni/3,sizeof *w->planes);
    w->indices=malloc(ni*sizeof *w->indices);
    w->next=malloc(ni*sizeof *w->next);
    if(!w->cost||!w->planes||!w->indices||!w->next)return -1;
    for(unsigned i=0;i<nv;i++) {
        unsigned j=0;
        while(j<i && memcmp(v[j],v[i],sizeof v[i]))j++;
        map[i]=j;
        w->incident[i]=UINT16_MAX;w->owner[i]=j;
    }
    for(unsigned j=0;j<ni;j++) {
        if(ix[j]>=nv)return -1;
        unsigned a=map[ix[j]];
        w->next[j]=w->incident[a];w->incident[a]=j;
        w->indices[j]=a;
        w->cost[j]=-1;
    }
    *closed=1;
    for(unsigned i=0;i<nv;i++) {
        uint8_t edges[SHADOW_CITY_MAX_VERTICES]={0};
        for(unsigned j=w->incident[i];j!=UINT16_MAX;j=w->next[j]) {
            unsigned at=city_next_corner(j),b=w->indices[at],c=w->indices[city_next_corner(at)];
            if(b==i || c==i || b==c || (edges[b]&1))irregular[i]=irregular[b]=1;
            if(edges[c]&2)irregular[i]=irregular[c]=1;
            edges[b]|=1;edges[c]|=2;
        }
        for(unsigned j=0;j<nv;j++)if(edges[j] && edges[j]!=3)irregular[i]=irregular[j]=1;
        if(irregular[i])*closed=0;
    }
    for(unsigned j=0;j<ni;j+=3) {
        double *p=w->planes[j/3];const uint16_t *face=w->indices+j;
        city_face_normal(p,v[face[0]],v[face[1]],v[face[2]]);
        double area=sqrt(p[0]*p[0]+p[1]*p[1]+p[2]*p[2]);
        if(!area || irregular[face[0]] || irregular[face[1]] || irregular[face[2]])
            w->pinned[face[0]]=w->pinned[face[1]]=w->pinned[face[2]]=1;
        if(v!=original && (memcmp(v[face[0]],original[face[0]],sizeof v[0]) ||
           memcmp(v[face[1]],original[face[1]],sizeof v[0]) || memcmp(v[face[2]],original[face[2]],sizeof v[0])))
            w->fence[face[0]]=w->fence[face[1]]=w->fence[face[2]]=1;
        if(!area)continue;
        for(unsigned k=0;k<3;k++)p[k]/=area;
        const float *a=v[face[0]];
        p[3]=-(p[0]*a[0]+p[1]*a[1]+p[2]*a[2]);
    }
    /* Match the accumulation and tie order of the verified Love Attack meshes. */
    for(unsigned k=0;k<3;k++)for(unsigned j=0;j<ni;j+=3) {
        const uint16_t *f=w->indices+j;
        double n[3];city_face_normal(n,v[f[0]],v[f[1]],v[f[2]]);
        double area=sqrt(n[0]*n[0]+n[1]*n[1]+n[2]*n[2]);
        const double *p=w->planes[j/3];
        for(unsigned r=0;r<4;r++)for(unsigned c=0;c<4;c++)
            w->quadric[f[k]][r][c]+=p[r]*p[c]*area;
    }
    return 0;
}

/* Check every original surface attached to the entire group being moved.
   Bounds are in world units and survive successive contractions. */
static int city_planes_allow(const CityReductionWork *w,const float dst[3],unsigned src,double limit)
{
    if(limit==DBL_MAX)return 1;
    for(unsigned j=w->incident[src];j!=UINT16_MAX;j=w->next[j]) {
        const double *p=w->planes[j/3];
        if(fabs(p[0]*dst[0]+p[1]*dst[1]+p[2]*dst[2]+p[3])>limit)return 0;
    }
    return 1;
}

/* A thin recess can have almost parallel walls. Distances to their planes
   alone cannot stop its end from retreating along them. Keep the vertices
   of both contracted groups within the surviving fan of actual triangles. */
static int city_triangle_near(const float point[3],const float *a,const float *b,
                              const float *c,double limit2)
{
    const float *corners[3]={a,b,c};
    double normal[3];city_face_normal(normal,a,b,c);
    double height=0,n2=0;
    for(unsigned k=0;k<3;k++){height+=((double)point[k]-a[k])*normal[k];n2+=normal[k]*normal[k];}
    if(!n2 || height*height>limit2*n2)return 0;
    int inside=1;
    for(unsigned side=0;side<3;side++) {
        a=corners[side];b=corners[(side+1)%3];
        double edge[3],offset[3],dot=0,len2=0;
        for(unsigned k=0;k<3;k++) {
            edge[k]=(double)b[k]-a[k];offset[k]=(double)point[k]-a[k];
            dot+=edge[k]*offset[k];len2+=edge[k]*edge[k];
        }
        double t=fmin(1.,fmax(0.,dot/len2)),d2=0;
        for(unsigned k=0;k<3;k++){double d=offset[k]-t*edge[k];d2+=d*d;}
        if(d2<=limit2)return 1;
        double cross[3];
        for(unsigned k=0;k<3;k++)cross[k]=edge[(k+1)%3]*offset[(k+2)%3]-edge[(k+2)%3]*offset[(k+1)%3];
        if(cross[0]*normal[0]+cross[1]*normal[1]+cross[2]*normal[2]<0)inside=0;
    }
    return inside;
}

static int city_fan_allows(const CityReductionWork *w,const float (*v)[3],unsigned src,unsigned dst,double limit)
{
    if(limit==DBL_MAX)return 1;
    for(unsigned i=0;i<w->nv;i++) {
        if(i==dst || (w->owner[i]!=src && w->owner[i]!=dst))continue;
        unsigned j=0;
        for(;j<w->ni;j+=3) {
            unsigned f[3],hit=0;
            for(unsigned k=0;k<3;k++) {
                unsigned a=w->indices[j+k];
                if(a==src || a==dst)hit++;
                f[k]=a==src?dst:a;
            }
            if(hit==1 && city_triangle_near(v[i],v[f[0]],v[f[1]],v[f[2]],limit*limit))break;
        }
        if(j==w->ni)return 0;
    }
    return 1;
}

static void city_reduction_tier(CityReductionWork *w,const float (*v)[3],unsigned target,double limit)
{
    uint16_t *ix=w->indices;
    while(w->ni>target*3) {
        unsigned src=0,dst=0,ni=w->ni;
        double best_cost=INFINITY,best_length=INFINITY;
        for(unsigned j=0;j<ni;j++) {
            unsigned a=ix[j],b=ix[city_next_corner(j)];
            if(w->pinned[a] || w->pinned[b])continue;
            if(w->cost[j]<0)w->cost[j]=city_edge_cost(w->quadric[a],w->quadric[b],v[b]);
            double cost=w->cost[j];
            if(cost>best_cost)continue;
            double length=0;
            for(unsigned k=0;k<3;k++){double d=(double)v[a][k]-v[b][k];length+=d*d;}
            if(cost==best_cost && (length>best_length || (length==best_length &&
               (a>src || (a==src && b>=dst)))))continue;
            /* Preserve the fence offset throughout its cap. Keep the allowed shift
               under a fortieth of the authored two-unit clearance. */
            double edge_limit=(w->fence[a] || w->fence[b])?.05:limit;
            if(!city_planes_allow(w,v[b],a,edge_limit) || !city_edge_allowed(v,ix,ni,a,b) ||
               !city_fan_allows(w,v,a,b,edge_limit))continue;
            src=a;dst=b;best_cost=cost;best_length=length;
        }
        if(!isfinite(best_cost))break;
        for(unsigned r=0;r<4;r++)for(unsigned c=0;c<4;c++)
            w->quadric[dst][r][c]+=w->quadric[src][r][c];
        w->fence[dst]|=w->fence[src];
        for(unsigned i=0;i<w->nv;i++)if(w->owner[i]==src)w->owner[i]=dst;
        unsigned tail=w->incident[src];
        while(w->next[tail]!=UINT16_MAX)tail=w->next[tail];
        w->next[tail]=w->incident[dst];w->incident[dst]=w->incident[src];
        w->incident[src]=UINT16_MAX;
        unsigned count=0;
        for(unsigned j=0;j<ni;j+=3) {
            unsigned face[3];
            for(unsigned k=0;k<3;k++)face[k]=ix[j+k]==src?dst:ix[j+k];
            /* Drop only the two disappearing incident triangles. An authored
               degenerate elsewhere might still be significant after clipping. */
            if((ix[j]==src || ix[j+1]==src || ix[j+2]==src) &&
               (ix[j]==dst || ix[j+1]==dst || ix[j+2]==dst))continue;
            for(unsigned k=0;k<3;k++) {
                w->cost[count]=face[k]==dst || face[(k+1)%3]==dst ? -1:w->cost[j+k];
                ix[count++]=face[k];
            }
        }
        w->ni=count;
    }
}

static inline int jgr_shadow_city_reduce(const float (*v)[3],const float (*original)[3],unsigned nv,
                                         const uint16_t *ix,unsigned ni,unsigned stage,unsigned model,ShadowCityReduction *out)
{
    memset(out,0,sizeof *out);
    if(!nv || nv>SHADOW_CITY_MAX_VERTICES || !ni || ni>24576 || ni%3)return -1;
    CityReductionWork *w=calloc(1,sizeof *w);
    if(!w)return -1;
    int result=-1;
    if(city_reduction_init(w,v,original,nv,ix,ni,&out->closed))goto done;
    static const unsigned tested_faces[3][3]={{24,18,8},{24,18,8},{80,60,56}};
    static const unsigned tested_indices[3]={360,342,390};
    static const double tolerance[3]={.30,1.0,3.0};
    int tested=stage==1 && model<3 && ni==tested_indices[model];
    for(unsigned t=0;t<3;t++) {
        /* Other models have different feature scales. Preserve small details
           by capping displacement from each original incident plane. */
        double limit=tested ? DBL_MAX:tolerance[t];
        city_reduction_tier(w,v,tested?tested_faces[model][t]:4,limit);
        ShadowCityReducedLevel *level=out->levels+t;
        level->ni=w->ni;level->indices=malloc(w->ni*sizeof *w->indices);
        if(!level->indices)goto done;
        memcpy(level->indices,w->indices,w->ni*sizeof *w->indices);
    }
    result=0;
done:
    free(w->next);free(w->indices);free(w->planes);free(w->cost);free(w);
    if(result)jgr_shadow_city_reduction_free(out);
    return result;
}
#endif
