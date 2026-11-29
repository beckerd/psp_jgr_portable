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
static unsigned checks,reuses;
static void check(Collision *c,float x,float y,float z)
{
    float old[3]={x-2,y,z},a[3]={x,y,z},b[3]={x,y+7,z};
    ColBodyHit want[32]={0},got[32]={0};
    int expected=body_query(c,old,a,b,2.f,65535,want,32);
    for(unsigned repeat=0;repeat<2;repeat++) {
        unsigned before=begins,hits=collision_profile.body_query_reuse;
        int n=col_body(c,old,a,b,2.f,65535,got,32);
        assert(n==expected && !memcmp(got,want,n*sizeof *got) && !depth && begins==ends);
        unsigned reused=collision_profile.body_query_reuse-hits;
        assert(begins-before==!reused);reuses+=reused;checks++;
    }
}
static void check_rigid_surface(Collision *c,const ColTri *first,const ColTri *second)
{
    int handle=col_surface_add(c,first,first,1);
    assert(handle);
    ColSurfaceBounds bounds;
    assert(surface_valid(second,NULL,1,bounds.low,bounds.high));
    assert(!col_surface_advance_rigid(c,handle+1,second,1,&bounds));
    assert(!col_surface_advance_rigid(c,handle,second,2,&bounds));
    assert(!col_surface_advance_rigid(c,handle,second,1,NULL));
    assert(!col_surface_advance_rigid(c,handle,first,1,&bounds));
    ColSurfaceBounds invalid=bounds;invalid.high[1]=NAN;
    assert(!col_surface_advance_rigid(c,handle,second,1,&invalid));
    invalid.high[1]=bounds.low[1]-1.f;
    assert(!col_surface_advance_rigid(c,handle,second,1,&invalid));
    ColSurface *s=surface_slot(c,handle);
    assert(s->current==first && s->previous==first);
    assert(col_surface_advance_rigid(c,handle,second,1,&bounds));
    assert(s->current==second && s->previous==first);
    assert(!memcmp(s->low,bounds.low,sizeof s->low) && !memcmp(s->high,bounds.high,sizeof s->high));
    check(c,1,5,1);
    assert(col_surface_advance_rigid(c,handle,second,1,NULL));
    assert(s->current==second && s->previous==second);
    assert(col_surface_remove(c,handle));
    assert(!col_surface_advance_rigid(c,handle,first,1,&bounds));
}
int main(void)
{
    Collision c={0};ColTri t[2]={
        {.v={-32,0,-32,0,0,32,32,0,-32},.mask=65535},
        {.v={-32,8,-32,0,8,32,32,8,-32},.mask=65535,.dbl=COL_PATCH_REVERSED}};
    assert(!col_set_world(&c,t,2));
    for(int x=-36;x<=36;x+=3)for(int y=-2;y<14;y+=2)check(&c,x,y,2);
    int handle=col_surface_add(&c,t,t,1);assert(handle);
    for(unsigned step=0;step<16;step++) {
        ColTri moved=t[0];for(unsigned p=0;p<3;p++)moved.v[p*3+1]=step;
        assert(col_surface_publish(&c,handle,&moved,t,1));check(&c,1,5,1);
    }
    assert(col_surface_remove(&c,handle));check(&c,1,5,1);
    /* Equal material metadata, with the second sample raised eight units. */
    ColTri raised=t[0];memcpy(raised.v,t[1].v,sizeof raised.v);
    check_rigid_surface(&c,t,&raised);col_free(&c);
    assert(!col_set_world(&c,t+1,1));check(&c,1,5,1);col_free(&c);
    check(NULL,0,0,0);check(&c,0,0,0);assert(reuses>100);
    printf("collision cache checks passed: %u queries, %u hits skip register scopes; moving surfaces and world replacement preserved\n",checks,reuses);
}
