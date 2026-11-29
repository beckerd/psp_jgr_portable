/* Compare the enemy floor query against an independently executed full probe.
   The exact-result cache is cleared each time so the comparison also exercises
   the cached candidate list when the actors take slightly different steps. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../src/collide.c"

static unsigned checks, hits;
static int compare_floor(Collision *c,const float start[3],const float end[3],
                         unsigned mask,ColHit *result)
{
    ColHit want={0},got={0};
    reuse_forget(c);
    int old_result=col_probe(c,start,end,mask,&want);
    reuse_forget(c);
    int new_result=col_probe_gang_floor(c,start,end,mask,&got);
    if(old_result!=new_result || (old_result && memcmp(&want,&got,sizeof got))){
        fprintf(stderr,"floor mismatch at (%g,%g,%g) to (%g,%g,%g), mask %u, result %d/%d, triangle %d/%d\n",
                start[0],start[1],start[2],end[0],end[1],end[2],mask,old_result,new_result,want.tri,got.tri);
        assert(0);
    }
    if(result)*result=got;
    checks++;hits+=new_result;
    return new_result;
}

static void walk_city(const char *path)
{
    Collision c={0};
    assert(!col_load(&c,path) && c.source && c.source->nworld);
    unsigned seed=12345;
    static const unsigned masks[]={99,0,2,65535};
    for(unsigned location=0;location<450;location++){
        seed=seed*1664525u+1013904223u;
        const ColTri *t=static_triangle(&c,seed%c.source->nworld);
        float center[3];
        for(unsigned axis=0;axis<3;axis++)center[axis]=(t->v[axis]+t->v[axis+3]+t->v[axis+6])/3.f;
        for(unsigned step=0;step<12;step++){
            float a[3]={center[0]+step*.25f,center[1]+3.f,center[2]+step*.125f};
            float b[3]={a[0]+.75f,center[1]-1.f,a[2]-.25f};
            compare_floor(&c,a,b,masks[location%4],NULL);
            if(step==11){
                b[0]+=24.f;compare_floor(&c,a,b,99,NULL);
                b[1]=a[1]-3000.f;b[0]=a[0];b[2]=a[2];compare_floor(&c,a,b,0,NULL);
                compare_floor(&c,b,a,99,NULL);
            }
        }
    }
    col_free(&c);
}

static ColTri platform(float height,unsigned surface)
{
    ColTri tri={.v={-24,height,-24, 0,height,24, 24,height,-24},.surf=surface,.mask=99};
    return tri;
}

static void world_changes(void)
{
    Collision c={0};ColHit hit;
    assert(!col_load(&c,"stage6.col"));
    /* Use a fresh slice well above the city's rooftops. Two registered
       static faces and a moving platform deliberately tie in this slice. */
    const float a[3]={4.125f,4004,2.f},b[3]={4.25f,3998,2.f};
    assert(!compare_floor(&c,a,b,99,&hit));
    ColTri fixed[2]={platform(4000,3),platform(4000,4)};
    assert(!col_add(&c,fixed,2));
    assert(compare_floor(&c,a,b,99,&hit) && hit.surf==3);
    int static_id=hit.tri;
    ColTri current=platform(4000,7),previous=current;
    int handle=col_surface_add(&c,&current,&previous,1);assert(handle);
    assert(compare_floor(&c,a,b,99,&hit) && hit.tri==static_id);
    for(unsigned tick=0;tick<8;tick++){
        previous=current;
        current=platform((tick&1)?3999.f:4001.f,7);
        assert(col_surface_publish(&c,handle,&current,&previous,1));
        assert(compare_floor(&c,a,b,99,&hit) && hit.surf==((tick&1)?3:7));
    }
    assert(col_surface_remove(&c,handle));
    assert(compare_floor(&c,a,b,99,&hit) && hit.tri==static_id);
    col_reset_extra(&c);assert(!compare_floor(&c,a,b,99,&hit));
    ColTri dense[40];
    for(unsigned i=0;i<40;i++)dense[i]=platform(3999.f+i*.0625f,3+i);
    assert(!col_add(&c,dense,40));
    assert(compare_floor(&c,a,b,99,&hit) && hit.surf==42);
    col_reset_extra(&c);assert(!compare_floor(&c,a,b,99,&hit));
    assert(!col_set_world(&c,fixed,2));
    assert(compare_floor(&c,a,b,99,&hit) && hit.surf==3);
    col_free(&c);assert(!col_load(&c,"stage6.col"));
    assert(!compare_floor(&c,a,b,99,&hit));col_free(&c);
}

int main(int argc,char **argv)
{
    assert(argc==2 && !chdir(argv[1]));
    static const char *const stages[]={"stage1.col","stage2.col","stage3.col","stage5.col","stage6.col"};
    for(unsigned i=0;i<sizeof stages/sizeof stages[0];i++)walk_city(stages[i]);
    world_changes();
    assert(hits && hits<checks);
    printf("gang floor checks passed: %u exact comparisons, %u hits, %u misses\n",checks,hits,checks-hits);
    return 0;
}
