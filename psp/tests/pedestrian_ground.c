#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../src/collide.c"
#include "../src/collision_read.h"
static unsigned checks;
static void check(Collision *c,float x,float y,float z)
{
    ColHit h;float expected=col_ground(c,x,y+20.f,z,0,60.f,&h)?h.p[1]:y;
    ColProfile before,after;col_profile_totals(&before);
    ColReadGround q;col_read_ground_begin(&q,c,x,y,z);unsigned chunks=0;
    while(!col_read_ground_step(&q))assert(++chunks<100000);
    col_profile_totals(&after);assert(!memcmp(&before,&after,sizeof before));
    if(memcmp(&expected,&q.height,4)) {
        fprintf(stderr,"ground mismatch at %.9g %.9g %.9g: %.9g %.9g\n",x,y,z,expected,q.height);assert(0);
    }
    checks++;
}
static void sample(Collision *c)
{
    unsigned stride=c->ntri>2000 ? (unsigned)c->ntri/2000:1;
    for(unsigned i=0;i<(unsigned)c->ntri;i+=stride) {
        const ColTri *t,*previous;assert(col_contact(c,i,&t,&previous));
        float x=(t->v[0]+t->v[3]+t->v[6])/3.f,y=(t->v[1]+t->v[4]+t->v[7])/3.f,z=(t->v[2]+t->v[5]+t->v[8])/3.f;
        check(c,x,y+10.f,z);check(c,t->v[0],t->v[1],t->v[2]);
        check(c,nextafterf(x,INFINITY),y-30.f,nextafterf(z,-INFINITY));
    }
}
int main(int argc,char **argv)
{
    Collision c={0};ColTri t[3]={
        {.v={-256,0,-256,0,0,256,256,0,-256},.mask=65535},
        {.v={-256,10,-256,256,10,-256,0,10,256},.mask=65535,.dbl=COL_PATCH_REVERSED},
        {.v={-256,20,-256,0,20,256,256,20,-256},.mask=65535,.dbl=COL_PATCH_BIT31}};
    assert(!col_set_world(&c,t,3));sample(&c);
    for(int x=-300;x<=300;x+=13)for(int z=-300;z<=300;z+=17)check(&c,x,15.f,z);
    int handle=col_surface_add(&c,t+2,t+2,1);assert(handle);sample(&c);
    assert(col_surface_remove(&c,handle));col_free(&c);
    assert(!col_set_world_incremental(&c,t,3));sample(&c);col_free(&c);
    check(&c,0,0,0);check(NULL,0,0,0);check(&c,INFINITY,3,0);
    for(int i=1;i<argc;i++){assert(!col_load(&c,argv[i]));sample(&c);col_free(&c);}
    printf("ground checks passed: %u\n",checks);return 0;
}
