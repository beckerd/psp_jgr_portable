#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include "portable_mesh_lod.h"
static const unsigned faces[12][3]={{0,2,1},{0,3,2},{4,5,6},{4,6,7},{0,1,5},{0,5,4},{1,2,6},{1,6,5},{2,3,7},{2,7,6},{3,0,4},{3,4,7}};
static void cube(JgrMeshLod *m,double height)
{
    *m=(JgrMeshLod){0};
    for(unsigned i=0;i<8;i++){
        const double p[3]={(i==1||i==2||i==5||i==6)?1.:0.,(i==2||i==3||i==6||i==7)?height:0.,i>=4?4.:0.};
        assert(jgr_lod_point(m,i,0,p)==i);
    }
    memcpy(m->triangles,faces,sizeof faces);m->triangle_count=12;
}
static unsigned surviving(const JgrMeshLod *m)
{
    unsigned n=0;for(unsigned i=0;i<m->triangle_count;i++){
        unsigned a=jgr_lod_root(m,m->triangles[i][0]),b=jgr_lod_root(m,m->triangles[i][1]),c=jgr_lod_root(m,m->triangles[i][2]);n+=a!=b&&b!=c&&a!=c;
    }return n;
}
int main(void)
{
    JgrMeshLod *m=malloc(sizeof *m),*copy=malloc(sizeof *copy);assert(m&&copy);
    cube(m,10);*copy=*m;jgr_lod_reduce(m,0);assert(!memcmp(m,copy,sizeof *m));
    jgr_lod_reduce(m,1.5);assert(m->changed && surviving(m)<12 && surviving(m)>=2);
    for(unsigned i=0;i<m->points_count;i++){
        unsigned r=jgr_lod_root(m,i);assert(jgr_lod_distance(m->points[i].p,m->points[r].p)<=2.25);
        assert(m->points[i].owner==m->points[r].owner);
    }
    assert(!memcmp(m->aliases,copy->aliases,sizeof m->aliases));
    assert(!memcmp(m->triangles,copy->triangles,sizeof m->triangles));
    /* Source triangles stay in order; a material emitter filters only
       collapsed degenerates and retains its own corner attributes. */
    for(unsigned i=0;i<12;i++){
        unsigned old[3],next[3];for(unsigned k=0;k<3;k++){old[k]=faces[i][k];next[k]=jgr_lod_root(m,old[k]);}
        if(next[0]==next[1]||next[1]==next[2]||next[2]==next[0])continue;
        double a[3],b[3],dot=0;jgr_lod_normal(copy,old,a);jgr_lod_normal(m,next,b);for(unsigned k=0;k<3;k++)dot+=a[k]*b[k];assert(dot>0);
    }
    cube(m,100);*copy=*m;jgr_lod_reduce(m,2);assert(!m->changed && surviving(m)==12); /* long poles */
    cube(m,100);jgr_lod_reduce(m,4);assert(!m->changed && surviving(m)==12);
    cube(m,10);jgr_lod_reduce(m,4);assert(m->changed && surviving(m)>=2);
    for(unsigned i=0;i<m->points_count;i++)assert(jgr_lod_distance(m->points[i].p,m->points[jgr_lod_root(m,i)].p)<=16.);
    cube(m,10);m->triangle_count=4;*copy=*m;jgr_lod_reduce(m,2);assert(!memcmp(m,copy,sizeof *m)); /* flat signs/cables */
    *m=(JgrMeshLod){0};
    for(unsigned c=0;c<3;c++){
        for(unsigned v=0;v<4;v++){double p[3]={c*20.+(v&1),v>=2?15.:0.,0};jgr_lod_point(m,c*4+v,0,p);}
        unsigned t[4][3]={{c*4,c*4+1,c*4+2},{c*4+1,c*4+3,c*4+2},{c*4+2,c*4+1,c*4},{c*4+2,c*4+3,c*4+1}};
        memcpy(m->triangles+c*4,t,sizeof t);m->triangle_count+=4;
    }
    jgr_lod_reduce(m,2);assert(!m->changed && surviving(m)==12); /* independent thin legs */
    cube(m,10);for(unsigned i=0;i<8;i++)m->points[i].owner=(i==1||i==2||i==5||i==6);jgr_lod_reduce(m,1.5);assert(!m->changed);
    cube(m,10);unsigned p=jgr_lod_point(m,200,1,m->points[0].p);assert(p!=0); /* shared position, different bone */
    cube(m,10);assert(jgr_lod_point(m,200,0,m->points[0].p)==0);jgr_lod_reduce(m,1.5);assert(jgr_lod_root(m,jgr_lod_alias(m,200,0))==jgr_lod_root(m,0));
    *m=(JgrMeshLod){0};for(unsigned i=0;i<JGR_LOD_VERTICES+1;i++){double p[3]={(double)i,0,0};jgr_lod_point(m,i,0,p);}assert(m->disabled);jgr_lod_reduce(m,2);assert(!m->changed);
    cube(m,10);m->points[1].parent=0; /* accumulated movement is checked against every original point */
    m->points[1].p[0]=1.4;m->points[2].p[0]=-1.;m->points[2].p[1]=0;m->points[2].p[2]=0;
    assert(!jgr_lod_valid(m,0,2,2.25));
    free(m);free(copy);puts("far detail checks passed: original error bound, winding, seams, bone owners, thin faces and bounded fallback");return 0;
}
