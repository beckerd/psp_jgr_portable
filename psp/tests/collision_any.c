#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "collision_math.h"
static unsigned begins,ends,depth;
static void counted_begin(CollisionMathState *s){assert(!depth++);begins++;collision_math_begin(s);}
static void counted_end(const CollisionMathState *s){assert(depth--==1);ends++;collision_math_end(s);}
#define collision_math_begin counted_begin
#define collision_math_end counted_end
#include "../src/collide.c"

static unsigned checks;
static int accept_surface(const ColTri *t,const float *normal,const void *context)
{(void)normal;return t->surf==*(const unsigned *)context;}
static void check(Collision *c,const float *a,const float *b,unsigned mask)
{
    ColHit expected={0},filtered={0},got={0};unsigned surface=2;
    reuse_forget(c);
    int nearest=col_probe(c,a,b,mask,&expected);
    int accepted=col_probe_filtered(c,a,b,mask,accept_surface,&surface,&filtered);
    reuse_forget(c);
    for(unsigned repeat=0;repeat<2;repeat++) {
        assert(col_probe_any(c,a,b,mask)==nearest);
        assert(!depth && begins==ends);checks++;
    }
    /* Any-hit cache entries must not masquerade as complete or nearest
       results. The first source hit need not be the closest/accepted one. */
    assert(col_probe(c,a,b,mask,&got)==nearest);
    if(nearest)assert(!memcmp(&got,&expected,sizeof got));
    reuse_forget(c);assert(col_probe_any(c,a,b,mask)==nearest);
    memset(&got,0,sizeof got);
    assert(col_probe_filtered(c,a,b,mask,accept_surface,&surface,&got)==accepted);
    if(accepted)assert(!memcmp(&got,&filtered,sizeof got));
    assert(!depth && begins==ends);checks+=3;
}
static ColTri floor_triangle(float y,unsigned surf,unsigned mask,unsigned flags)
{
    ColTri t={.v={-64,y,-64,0,y,64,64,y,-64},.surf=surf,.mask=mask,.dbl=flags};return t;
}
int main(void)
{
    Collision c={0};ColTri triangles[24];
    for(unsigned i=0;i<24;i++)triangles[i]=floor_triangle((float)i,1+i%3,1u<<(i%2),i%4);
    assert(!col_set_world(&c,triangles,24));
    const float a[3]={0,30,0},b[3]={0,-4,0};
    ColHit h;reuse_forget(&c);assert(col_probe_any(&c,a,b,3));
    ColRayReuse *entry=ray_reuse+ray_reuse_slot(a,b,3);
    assert(entry->world==&c && entry->count==1 && entry->result_kind==COL_RAY_ANY);
    float first=entry->contact[0].hit.point[1];
    assert(col_probe(&c,a,b,3,&h));assert(h.p[1]>first);
    for(int x=-70;x<=70;x+=7)for(int z=-60;z<=60;z+=12)for(unsigned mask=0;mask<4;mask++) {
        float from[3]={x,30,z},to[3]={x+2,-5,z+3};
        check(&c,from,to,mask);check(&c,to,from,mask);
    }
    /* No static hit is cached while a moving owner crosses the ray. */
    const float ma[3]={200,30,0},mb[3]={200,-4,0};
    ColTri moving=floor_triangle(12,2,3,0),previous=moving;
    for(unsigned i=0;i<3;i++)moving.v[i*3]+=200;
    int handle=col_surface_add(&c,&moving,&previous,1);assert(handle);
    for(unsigned step=0;step<16;step++) {
        previous=moving;moving=floor_triangle(step,2,3,0);
        for(unsigned i=0;i<3;i++)moving.v[i*3]+=step%2 ? 400:200;
        assert(col_surface_publish(&c,handle,&moving,&previous,1));check(&c,ma,mb,3);
    }
    assert(col_surface_remove(&c,handle));check(&c,ma,mb,3);
    /* A negative static result must retire after appended/replaced world
       geometry, and a positive result after its owner disappears. */
    moving=floor_triangle(4,2,3,0);for(unsigned i=0;i<3;i++)moving.v[i*3]+=200;
    assert(!col_add(&c,&moving,1));check(&c,ma,mb,3);
    col_reset_extra(&c);check(&c,ma,mb,3);
    assert(!col_set_world_incremental(&c,&moving,1));check(&c,ma,mb,3);
    assert(!col_set_world_incremental(&c,triangles,24));check(&c,a,b,3);
    col_free(&c);check(&c,a,b,3);check(NULL,a,b,3);
    check(&c,a,a,0);float invalid[3]={NAN,0,0};check(&c,invalid,b,3);
    assert(!col_probe(&c,a,b,3,NULL));assert(begins==ends && !depth);
    printf("camera obstruction checks passed: %u comparisons, nearest/filtered cache isolation, moving surfaces and world edits\n",checks);
}
