/* Compare the enemy floor query against an independently executed full probe.
   The exact-result cache is cleared each time so the comparison also exercises
   the cached candidate list when the actors take slightly different steps.
   Squads of several sizes then probe in turn, each actor at its own place:
   the kept regions are used out of order, and given up when the squad needs
   more of them than there are. */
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

/* Whether a probe made a region anew: only that writes to the regions (a
   kept one that serves a probe has its time of use and its hint noted
   beside them). */
static unsigned made;
static int compare_kept(Collision *c,const float start[3],const float end[3])
{
    static ColFootRegion before[COL_FOOT_REGIONS];
    memcpy(before,foot_regions,sizeof before);
    int result=compare_floor(c,start,end,99,NULL);
    made+=memcmp(before,foot_regions,sizeof before)!=0;
    return result;
}
static void walk_squads(const char *path)
{
    Collision c={0};
    assert(!col_load(&c,path) && c.source && c.source->nworld);
    unsigned seed=777;
    /* fewer actors than the eight places there once were, more than those and
       fewer than the places there are, and more than there are */
    static const unsigned sizes[]={6,COL_FOOT_REGIONS-8,COL_FOOT_REGIONS+16};
    enum {MOST=COL_FOOT_REGIONS+16};
    for(unsigned squad=0;squad<3;squad++){
        static float at[MOST][3];unsigned count=sizes[squad];
        for(unsigned i=0;i<count;i++){
            seed=seed*1664525u+1013904223u;
            const ColTri *t=static_triangle(&c,(seed>>8)%c.source->nworld);
            for(unsigned axis=0;axis<3;axis++)at[i][axis]=(t->v[axis]+t->v[axis+3]+t->v[axis+6])/3.f;
        }
        /* Standing: every actor asks about the same spot again, in turn and
           then in the opposite order. A squad that fits makes each of its
           regions once. */
        for(unsigned turn=0;turn<6;turn++){
            if(turn==1)made=0;
            for(unsigned n=0;n<count;n++){
                unsigned i=turn&1 ? count-1u-n:n;
                float a[3]={at[i][0],at[i][1]+3.f,at[i][2]},b[3]={at[i][0],at[i][1]-1.f,at[i][2]};
                compare_kept(&c,a,b);
            }
        }
        if(count<=COL_FOOT_REGIONS)assert(!made);
        /* Walking: each on its own way a few units a turn, across the edges
           of its region and of the city's cells; every fifth turn back to
           where it stood. */
        made=0;
        for(unsigned turn=0;turn<48;turn++)for(unsigned i=0;i<count;i++){
            float way=turn%5u==4u ? 0.f:(float)turn*2.75f;
            float a[3]={at[i][0]+way*((i&1u) ? 1.f:-.5f),at[i][1]+3.f,at[i][2]+way*((i&2u) ? .75f:-1.f)};
            float b[3]={a[0]+.5f,at[i][1]-1.f,a[2]-.25f};
            compare_kept(&c,a,b);
        }
        assert(made); /* the walk leaves its regions */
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
    for(unsigned i=0;i<sizeof stages/sizeof stages[0];i++){walk_city(stages[i]);walk_squads(stages[i]);}
    world_changes();
    assert(hits && hits<checks);
    printf("gang floor checks passed: %u exact comparisons, %u hits, %u misses\n",checks,hits,checks-hits);
    return 0;
}
