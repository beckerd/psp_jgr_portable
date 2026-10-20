#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "stage.h"
#include "ge_projection.h"
#include "pspgu.h"

/* The production visibility loader owns these after validating the bank.
   Exercise both ownership and compatibility failures at the replay boundary. */
typedef struct {char magic[4];unsigned objects,occluders,key;int grid_x,grid_z;unsigned grid_w,grid_h,groups;} StageVisibilityHeader;
static const unsigned char *visibility_owner;
static unsigned char visibility_arena[sizeof(StageVisibilityHeader)] __attribute__((aligned(16)));
static unsigned drawn,clipped;
static const unsigned short *expected_indices;
static const JgsVert *expected_vertices;
static int expected_face=GU_CCW;
static void bind_tex(Stage *s,int t){(void)s;assert(t==7);}
static void draw_indexed(Stage *s,const JgsVert *v,const unsigned short *ix,unsigned n)
{
    (void)s;
    assert(v==expected_vertices && ix==expected_indices && n==12);
    assert(gu_depthoffset==8 && gu.depthmask && gu.enabled[GU_CULL_FACE] && gu.frontface==expected_face);
    drawn+=n;
}
static unsigned skyclip_triangle(const JgsVert tri[3],const float p[6][4],JgsVert out[27])
{(void)p;memcpy(out,tri,3*sizeof *tri);clipped++;return 3;}
static void draw_clipped(Stage *s,const JgsVert *v,unsigned n)
{(void)s;(void)v;assert(n==3 && gu_depthoffset==8 && gu.depthmask && gu.frontface==expected_face);drawn+=n;}
#include "stage_signs.inc"

int main(void)
{
    JgsBatch batches[4700]={{0}};JgsVert v[3]={{0}};unsigned short ix[375]={0};
    Stage s={.base=(unsigned char *)v,.batch=batches,.vert=v,.idx=ix};
    signed char objects[4096],visible[4096];float planes[6][4]={{0}};
    memset(objects,-1,sizeof objects);memset(visible,-1,sizeof visible);
    assert(sizeof stage_sign_ranges/sizeof *stage_sign_ranges==9);
    for(unsigned i=0;i<9;i++)assert(stage_sign_ranges[i].count==12);
    const StageSignRange *r=stage_sign_ranges;
    batches[r->batch].tex=7;objects[r->object]=visible[r->batch]=0;
    expected_vertices=v;expected_indices=ix+r->first;
    StageVisibilityHeader *h=(void *)visibility_arena;h->key=stage_sign_key;
    stage_draw_signs(&s,planes,objects,visible,0);assert(!drawn);
    visibility_owner=s.base;h->key^=1;
    stage_draw_signs(&s,planes,objects,visible,0);assert(!drawn);
    h->key=stage_sign_key;
    stage_draw_signs(&s,planes,objects,visible,0);
    assert(drawn==12 && !clipped && !gu_depthoffset && !gu.depthmask && gu.frontface==GU_CW);
    objects[r->object]=1;stage_draw_signs(&s,planes,objects,visible,0);
    assert(drawn==24 && clipped==4 && !gu_depthoffset && !gu.depthmask && gu.frontface==GU_CW);
    objects[r->object]=0;expected_face=GU_CW;
    stage_draw_signs(&s,planes,objects,visible,2);
    assert(drawn==36 && !gu_depthoffset && !gu.depthmask && gu.frontface==GU_CCW);
    expected_face=GU_CCW;visible[r->batch]=-1;
    stage_draw_signs(&s,planes,objects,visible,0);assert(drawn==36);
    visible[r->batch]=0;objects[r->object]=-1;
    stage_draw_signs(&s,planes,objects,visible,0);assert(drawn==36);
    /* Resident paged geometry uses the same calibrated index spans. */
    StageBatchGeometry geometry[4700]={{0}};
    JgsVert paged_vertices[3]={{0}};unsigned short paged_indices[375]={0};
    geometry[r->batch]=(StageBatchGeometry){paged_vertices,paged_indices};
    s.geometry=geometry;objects[r->object]=0;
    expected_vertices=paged_vertices;expected_indices=paged_indices+r->first;
    stage_draw_signs(&s,planes,objects,visible,0);
    assert(drawn==48 && !gu_depthoffset && !gu.depthmask && gu.frontface==GU_CW);
    puts("Pink replay winding, clipping, visibility, bank binding and state restoration passed");
    return 0;
}
