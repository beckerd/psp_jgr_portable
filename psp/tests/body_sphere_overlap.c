/* enemy_body_sphere_overlap on made-up pairs of spheres: far apart, deep
   inside one another, and above all within a hair of touching, where the
   source's rounding decides. Built twice: as the enemies' contact tests
   use it, and (with OVERLAP_REFERENCE and JGR_NO_BODY_BROADPHASE) as the
   source's multiply-adds and root for every pair. The two programs must
   print the same lines (test_body_sphere_overlap.py); the first also
   compares every pair with player_body_sphere_overlap as the game has it
   and counts the multiply-adds it still does. No game data is used. */
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "source_fmac.h"
static unsigned long multiply_adds;
static inline float counted_fmac(float x,float y,float z){multiply_adds++;return source_fmac(x,y,z);}
#define source_fmac counted_fmac
#include "player_body.h"
#undef source_fmac
#include "enemy_body_overlap.h"
#ifdef OVERLAP_REFERENCE
#define overlap player_body_sphere_overlap
#else
static int overlap(const float a[4],const float b[4])
{
    int quick=enemy_body_sphere_overlap(a,b);
    unsigned long before=multiply_adds;
    int plain=player_body_sphere_overlap(a,b);
    multiply_adds=before; /* the comparison's own are not the quick test's */
    if(quick!=plain) {
        fprintf(stderr,"differs: (%a,%a,%a,%a) (%a,%a,%a,%a): %d, the game's own test %d\n",
                (double)a[0],(double)a[1],(double)a[2],(double)a[3],(double)b[0],(double)b[1],(double)b[2],(double)b[3],quick,plain);
        assert(0);
    }
    return quick;
}
#endif

static uint64_t seed=UINT64_C(0x9e3779b97f4a7c15);
static uint32_t any(void){seed^=seed<<13;seed^=seed>>7;seed^=seed<<17;return (uint32_t)(seed>>20);}
static float unit(void){return (float)(any()&0xffffffu)/16777216.f;}       /* [0,1) */
static float within(float low,float high){return low+(high-low)*unit();}
static float steps(float value,int count)
{
    for(;count>0;count--)value=nextafterf(value,INFINITY);
    for(;count<0;count++)value=nextafterf(value,-INFINITY);
    return value;
}
static uint64_t digest;static unsigned long pairs,overlaps;
static void group_begin(void){digest=UINT64_C(1469598103934665603);pairs=overlaps=0;}
static void group_end(const char *name)
{printf("%s: %lu pairs, %lu overlap, %016llx\n",name,pairs,overlaps,(unsigned long long)digest);}
static void pair(const float a[4],const float b[4])
{
    /* either sphere may be the body's: both orders */
    int one=overlap(a,b),other=overlap(b,a);
    digest=(digest^(unsigned)(one|other<<1))*UINT64_C(1099511628211);
    pairs++;overlaps+=(unsigned)one;
}
/* A direction of made-up length 1 or so and a centre distance of `ratio`
   summed radii along it. */
static void placed(float a[4],float b[4],float size,float ratio)
{
    float direction[3],length;
    do {
        for(int i=0;i<3;i++)direction[i]=within(-1.f,1.f);
        length=sqrtf(direction[0]*direction[0]+direction[1]*direction[1]+direction[2]*direction[2]);
    } while(length<.1f);
    a[3]=size*within(.05f,1.f);b[3]=size*within(.05f,1.f);
    float distance=(a[3]+b[3])*ratio/length;
    for(int i=0;i<3;i++) {
        a[i]=size*within(-40.f,40.f);
        b[i]=a[i]+direction[i]*distance;
    }
}
int main(void)
{
    static const float sizes[]={1.5f,3.f,12.f,80.f,700.f,65536.f,0x1p40f};
    float a[4],b[4];
    /* Anywhere: from the same place to ten radii apart. */
    group_begin();
    for(unsigned n=0;n<400000;n++){placed(a,b,sizes[n%7u],within(0.f,n&1u ? 2.5f:10.f));pair(a,b);}
    group_end("anywhere");
    unsigned long far_adds=multiply_adds;
    /* Close to touching, in ever narrower bands about it; the last ones are
       a few of the smallest steps a coordinate can take. */
    static const float bands[]={.05f,.002f,.0011f,.0009f,.0002f,.00001f,.0000004f};
    for(unsigned band=0;band<7;band++) {
        char name[32];snprintf(name,sizeof name,"touching within %g",(double)bands[band]);
        group_begin();
        for(unsigned n=0;n<300000;n++){placed(a,b,sizes[n%7u],1.f+within(-bands[band],bands[band]));pair(a,b);}
        group_end(name);
    }
    /* Exactly touching, where the comparison is a strict one: along an
       axis, and along 3:4:0, 2:3:6 and 1:4:8 whose lengths are whole; then
       each coordinate of the second sphere in turn a few steps either way. */
    group_begin();
    static const float whole[4][4]={{1,0,0,1},{3,4,0,5},{2,3,6,7},{1,4,8,9}};
    for(unsigned n=0;n<40000;n++) {
        const float *w=whole[n&3u];float scale=(float)(1u<<(any()%12u))*(float)(1u+any()%7u);
        a[3]=scale*w[3]*.25f;b[3]=scale*w[3]*.75f;
        unsigned turn=any()%6u;
        for(int i=0;i<3;i++) {
            a[i]=(float)((int)(any()%2001u)-1000)*scale;
            float offset=w[(i+turn)%3]*scale;
            b[i]=a[i]+(turn>=3 ? -offset:offset);
        }
        pair(a,b);
        for(int i=0;i<4;i++)for(int step=-6;step<=6;step++) {
            float moved[4];memcpy(moved,b,sizeof moved);moved[i]=steps(moved[i],step);pair(a,moved);
        }
    }
    group_end("exactly touching and steps about it");
    /* Where the shortcuts hand over to the source's test: a thousandth
       either side of touching by the squares, half a thousandth by the
       distance. */
    group_begin();
    for(unsigned n=0;n<300000;n++) {
        float edge=n&1u ? sqrtf(1.001f):sqrtf(.999f);
        placed(a,b,sizes[n%7u],edge*(1.f+within(-.000003f,.000003f)));pair(a,b);
    }
    group_end("hand-over");
    /* The cube's own edge, twice the radii along one axis. */
    group_begin();
    for(unsigned n=0;n<100000;n++) {
        placed(a,b,sizes[n%7u],.3f);
        unsigned axis=any()%3u;float reach=(a[3]+b[3])*2.f;
        b[axis]=a[axis]+(n&1u ? reach:-reach);b[axis]=steps(b[axis],(int)(any()%9u)-4);pair(a,b);
    }
    group_end("cube edge");
    /* Outside what the shortcuts take: radii under one together, none,
       negative, huge, not numbers; coordinates huge, tiny, not numbers. */
    group_begin();
    static const float odd[]={0.f,-0.f,1e-42f,1e-30f,.25f,.5f,.999999f,1.f,1.000001f,-1.f,-3.f,7.f,
                              0x1p59f,0x1p60f,0x1.000002p60f,0x1p61f,0x1p63f,0x1p100f,3.4e38f,INFINITY,-INFINITY,NAN};
    enum {ODD=sizeof odd/sizeof *odd};
    for(unsigned n=0;n<600000;n++) {
        for(int i=0;i<4;i++){a[i]=any()%3u ? within(-4.f,4.f):odd[any()%ODD];b[i]=any()%3u ? within(-4.f,4.f):odd[any()%ODD];}
        if(n&1u){a[3]=odd[any()%ODD];b[3]=odd[any()%ODD];}
        pair(a,b);
    }
    group_end("odd values");
    /* Radii at the top of what the shortcuts take, the squares at their largest. */
    group_begin();
    for(unsigned n=0;n<100000;n++) {
        a[3]=0x1p59f;b[3]=steps(0x1p59f,-(int)(any()%3u));
        for(int i=0;i<3;i++){a[i]=within(-0x1p59f,0x1p59f);b[i]=a[i]+within(-0x1p61f,0x1p61f)*(n&1u ? 1.f:.3f);}
        pair(a,b);
    }
    group_end("largest radii");
    /* How many of the source's multiply-adds this build did: for the pairs
       of the first group, and for all. */
    fprintf(stderr,"multiply-adds %lu %lu\n",far_adds,multiply_adds);
    return 0;
}
