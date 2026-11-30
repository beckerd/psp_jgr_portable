#ifndef JGR_PORTABLE_MESH_LOD_H
#define JGR_PORTABLE_MESH_LOD_H
/* Setup-only, bounded endpoint collapses for explicitly selected distant
   props. Geometry aliases move together across material/UV seams; original
   UVs, colours, normals, material order and bone ownership stay attached to
   their corners. Every moved source point stays within error of its ORIGINAL
   position, rather than accumulating error over successive collapses.
   Small flat signs and long thin support faces are retained. */
#include <math.h>
#include <stdint.h>
#include <string.h>
#define JGR_LOD_VERTICES 1024u
#define JGR_LOD_TRIANGLES 512u
typedef struct {double p[3];unsigned parent,fixed,component;int owner;} JgrLodPoint;
typedef struct {unsigned source,point;int owner;} JgrLodAlias;
typedef struct {
    JgrLodPoint points[JGR_LOD_VERTICES];
    JgrLodAlias aliases[JGR_LOD_VERTICES];
    unsigned triangles[JGR_LOD_TRIANGLES][3];
    unsigned points_count,alias_count,triangle_count,disabled,changed;
} JgrMeshLod;
static unsigned jgr_lod_root(const JgrMeshLod *m,unsigned i)
{while(m->points[i].parent!=i)i=m->points[i].parent;return i;}
static double jgr_lod_distance(const double a[3],const double b[3])
{double d=0;for(unsigned k=0;k<3;k++){double x=a[k]-b[k];d+=x*x;}return d;}
static unsigned jgr_lod_alias(const JgrMeshLod *m,unsigned source,int owner)
{for(unsigned i=0;i<m->alias_count;i++)if(m->aliases[i].source==source && m->aliases[i].owner==owner)return m->aliases[i].point;return UINT32_MAX;}
static unsigned jgr_lod_point(JgrMeshLod *m,unsigned source,int owner,const double p[3])
{
    unsigned i=jgr_lod_alias(m,source,owner);if(i!=UINT32_MAX)return i;
    if(m->alias_count==JGR_LOD_VERTICES){m->disabled=1;return 0;}
    for(unsigned k=0;k<3;k++)if(!isfinite(p[k])){m->disabled=1;return 0;}
    for(i=0;i<m->points_count;i++)
        if(m->points[i].owner==owner && jgr_lod_distance(m->points[i].p,p)<=1e-12)break;
    if(i==m->points_count){memcpy(m->points[i].p,p,3*sizeof(double));m->points[i].parent=i;m->points[i].owner=owner;m->points_count++;}
    m->aliases[m->alias_count++]=(JgrLodAlias){source,i,owner};return i;
}
static void jgr_lod_normal(const JgrMeshLod *m,const unsigned t[3],double n[3])
{
    double a[3],b[3];for(unsigned k=0;k<3;k++){a[k]=m->points[t[1]].p[k]-m->points[t[0]].p[k];b[k]=m->points[t[2]].p[k]-m->points[t[0]].p[k];}
    for(unsigned k=0;k<3;k++)n[k]=a[(k+1)%3]*b[(k+2)%3]-a[(k+2)%3]*b[(k+1)%3];
}
static int jgr_lod_valid(const JgrMeshLod *m,unsigned src,unsigned dst,double limit)
{
    if(m->points[src].fixed || m->points[src].owner!=m->points[dst].owner)return 0;
    unsigned survivors=0;
    for(unsigned i=0;i<m->points_count;i++)if(jgr_lod_root(m,i)==src && jgr_lod_distance(m->points[i].p,m->points[dst].p)>limit)return 0;
    for(unsigned i=0;i<m->triangle_count;i++){
        unsigned old[3],next[3],has_src=0,has_dst=0;
        for(unsigned k=0;k<3;k++){old[k]=jgr_lod_root(m,m->triangles[i][k]);has_src|=old[k]==src;has_dst|=old[k]==dst;next[k]=old[k]==src?dst:old[k];}
        if(old[0]==old[1] || old[1]==old[2] || old[2]==old[0])continue;
        if(m->points[old[0]].component==m->points[src].component && !(has_src&&has_dst))survivors++;
        if(!has_src)continue;
        if(has_dst){
            /* Keep poles, cables and narrow long strips even when their
               thickness falls below the positional error allowance. */
            for(unsigned k=0;k<3;k++)if(jgr_lod_distance(m->points[old[k]].p,m->points[old[(k+1)%3]].p)>32.*32.)return 0;
        }else{
            double a[3],b[3],dot=0,aa=0,bb=0;jgr_lod_normal(m,old,a);jgr_lod_normal(m,next,b);
            for(unsigned k=0;k<3;k++){dot+=a[k]*b[k];aa+=a[k]*a[k];bb+=b[k]*b[k];}
            if(dot<=0 || dot*dot<.25*aa*bb)return 0;
        }
    }return survivors>=2;
}
static void jgr_lod_reduce(JgrMeshLod *m,double error)
{
    if(m->disabled || m->triangle_count<=8 || !(error>0) || error>8)return;
    /* A source node can contain several independent tiny meshes. Protect
       each simple component, not merely nodes with few total triangles:
       otherwise separate barrier legs or elevator rails could collapse to
       lines while a different part of the node still had plenty of faces. */
    unsigned component[JGR_LOD_VERTICES],counts[JGR_LOD_VERTICES]={0};
    for(unsigned i=0;i<m->points_count;i++)component[i]=i;
    for(unsigned i=0;i<m->triangle_count;i++){
        unsigned r[3];for(unsigned k=0;k<3;k++){r[k]=m->triangles[i][k];while(component[r[k]]!=r[k])r[k]=component[r[k]];}
        component[r[1]]=component[r[2]]=r[0];
    }
    for(unsigned i=0;i<m->points_count;i++){unsigned r=i;while(component[r]!=r)r=component[r];component[i]=r;}
    for(unsigned i=0;i<m->triangle_count;i++)counts[component[m->triangles[i][0]]]++;
    for(unsigned i=0;i<m->points_count;i++){
        m->points[i].fixed=counts[component[i]]<=4;
        m->points[i].component=component[i];
    }
    double limit=error*error;
    for(unsigned step=0;step<128;step++){
        unsigned best_src=UINT32_MAX,best_dst=UINT32_MAX;uint64_t best=UINT64_MAX;
        for(unsigned i=0;i<m->triangle_count;i++)for(unsigned k=0;k<3;k++){
            unsigned a=jgr_lod_root(m,m->triangles[i][k]),b=jgr_lod_root(m,m->triangles[i][(k+1)%3]);
            if(a==b)continue;
            if(a>b){unsigned swap=a;a=b;b=swap;}
            double distance=jgr_lod_distance(m->points[a].p,m->points[b].p);if(distance>limit)continue;
            uint64_t cost=(uint64_t)(distance*1048576.+.5);
            for(unsigned reverse=0;reverse<2;reverse++){
                unsigned src=reverse?a:b,dst=reverse?b:a;
                if(cost>best || (cost==best && (dst>best_dst || (dst==best_dst && src>=best_src))))continue;
                if(jgr_lod_valid(m,src,dst,limit)){best=cost;best_src=src;best_dst=dst;}
            }
        }
        if(best_src==UINT32_MAX)break;
        m->points[best_src].parent=best_dst;m->changed++;
    }
}
#endif
