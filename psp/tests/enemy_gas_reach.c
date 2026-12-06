/* The tear-gas contact test's early answers (enemy_gas.h), on made-up clouds
   and bodies: a sphere's kept place comes out again under another turn of the
   camera, and neither answer turns a sphere away that the contact test's own
   two questions (enemycombat.c body_contact, 0b5f90) would take up. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "enemy_gas.h"

static unsigned state=7;
static float between(float low,float high)
{state=state*1664525u+1013904223u;return low+(high-low)*(float)(state>>8)/16777216.f;}
/* body_contact's questions, asked of the exact node's sphere. */
static int taken_up(const float center[3],float radius,const float feet[3],float body,const float spheres[][4],int count)
{
    float reach=body+radius;
    if(isfinite(reach) && (fabsf(center[0]-feet[0])>reach || fabsf(center[1]-feet[1])>reach || fabsf(center[2]-feet[2])>reach))return 0;
    for(int i=0;i<count;i++) {
        if(!(spheres[i][3]>0))continue;
        float x=spheres[i][0]-center[0],y=spheres[i][1]-center[1],z=spheres[i][2]-center[2];
        if(spheres[i][3]+radius>sqrtf(x*x+y*y+z*z))return 1;
    }
    return 0;
}
/* A cloud's root turns about the upright axis: rows (co,0,sn), (0,1,0), (-sn,0,co). */
static void turned(float out[3],const float place[3],const float local[3],float sn,float co)
{out[0]=place[0]+co*local[0]+sn*local[2];out[1]=place[1]+local[1];out[2]=place[2]-sn*local[0]+co*local[2];}

int main(void)
{
    unsigned far=0,apart=0,left=0,touching=0,unbounded=0;
    for(unsigned trial=0;trial<300000;trial++) {
        float place[3]={between(-9000,9000),between(-200,200),between(-9000,9000)};
        float local[3]={between(-60,60),between(-10,60),between(-60,60)},radius=between(1,30);
        /* The turn the sphere was found with, with a table's small error in its cosine, and the turn it is asked with. */
        float found=between(-7,7),asked=between(-7,7);
        float sn=sinf(found),co=cosf(found)*(1.f+between(-2e-6f,2e-6f)),sn2=sinf(asked),co2=cosf(asked);
        float center[3],exact[3],kept[3],at[3];
        turned(center,place,local,sn,co);enemy_gas_sphere_keep(kept,center,place,sn,co);
        turned(exact,place,local,sn2,co2);enemy_gas_sphere_place(at,kept,place,sn2,co2);
        for(int k=0;k<3;k++)assert(fabsf(at[k]-exact[k])<.05f);
        /* A body somewhere about the sphere: far off, in reach, or at it. */
        float spread=trial%4==0 ? 500.f:trial%4==1 ? 70.f:trial%4==2 ? 30.f:12.f;
        float body=trial%50==7 ? INFINITY:between(8,20),feet[3],spheres[20][4];
        for(int k=0;k<3;k++)feet[k]=exact[k]+between(-spread,spread);
        float span=isfinite(body) ? body:15.f;
        for(int i=0;i<20;i++) {
            for(int k=0;k<3;k++)spheres[i][k]=feet[k]+between(-span,span)*.5f;
            spheres[i][3]=i%7==3 ? 0.f:between(.5f,4.f);
        }
        int taken=taken_up(exact,radius,feet,body,(const float (*)[4])spheres,20);
        int is_far=enemy_gas_sphere_far(at,radius,feet,body);
        int is_apart=enemy_gas_sphere_apart(at,radius,(const float (*)[4])spheres,20);
        assert(!(is_far || is_apart) || !taken);
        /* Without a finite reach the first answer is never given. */
        if(!isfinite(body)){assert(!is_far);unbounded++;}
        far+=is_far;apart+=!is_far && is_apart;left+=!is_far && !is_apart;touching+=taken;
    }
    /* Every answer is given often, all spheres that touch are left over, and few that are left over do not touch. */
    assert(far>100000 && apart>20000 && touching>50000 && left>=touching && left<touching+touching/10 && unbounded>1000);

    /* The spare unit: just inside it nothing is answered, just outside it both answers come. */
    const float feet[3]={100,20,-300},body[1][4]={{100,22,-300,3}};
    float near[3]={100,22,-300+3+5+.9f},clear[3]={100,22,-300+3+5+1.1f};
    assert(!enemy_gas_sphere_apart(near,5,body,1) && enemy_gas_sphere_apart(clear,5,body,1));
    float edge[3]={100+12+5+.9f,20,-300},beyond[3]={100+12+5+1.1f,20,-300};
    assert(!enemy_gas_sphere_far(edge,5,feet,12) && enemy_gas_sphere_far(beyond,5,feet,12));
    /* A body sphere without a radius is not asked, as in the contact test. */
    const float none[1][4]={{100,22,-300,0}};
    assert(enemy_gas_sphere_apart(near,5,none,1) && enemy_gas_sphere_apart(near,5,body,0));
    /* What is not a number gets no answer. */
    float nowhere[3]={NAN,22,-300};
    assert(!enemy_gas_sphere_far(nowhere,5,feet,12) && !enemy_gas_sphere_apart(nowhere,5,body,1));
    assert(!enemy_gas_sphere_far(beyond,NAN,feet,12) && !enemy_gas_sphere_apart(clear,NAN,body,1));
    assert(!enemy_gas_sphere_far(beyond,5,feet,NAN) && !enemy_gas_sphere_far(beyond,5,feet,INFINITY));
    printf("enemy gas reach: ok (%u far, %u apart, %u left, %u touching)\n",far,apart,left,touching);
    return 0;
}
