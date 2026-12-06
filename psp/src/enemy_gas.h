#ifndef JGR_ENEMY_GAS_H
#define JGR_ENEMY_GAS_H
#include <math.h>
/* 07a2d0..07ad28: Kidoutai grenade task, including the invisible ballistic
   flight and the two original impact animations. Fixed 30 Hz updates. */
#define ENEMY_GAS_CAPACITY 32
/* A cloud touches until its alpha has fallen to .4, at frame 96. */
#define ENEMY_GAS_REACH_FRAMES 100
/* Love Trap has sixteen anchored launchers; two volleys can overlap at
   90-tick spacing. A fixed pool avoids allocation while combat is busy. */
typedef struct {
    int active,state,age,variant,skin,wall;
    float pos[3],step[3],wall_pos[3],frame,alpha;
} EnemyGas;
typedef struct {
    EnemyGas gas[ENEMY_GAS_CAPACITY];
    unsigned created,impacts,dropped,expired;
    void *context;
    int (*probe)(void *,const float *,const float *,unsigned,float *,float *);
    void (*sound)(void *,int,const float *);
    unsigned (*random15)(void *);
    int (*atan_bam)(float,float);
    float (*sin_bam)(int);
    float frames;
} EnemyGases;
int enemy_gas_create(EnemyGases *,const float *origin,const float *feet,float speed,int heading,int aim,int skin);
void enemy_gas_tick(EnemyGases *);
void enemy_gas_reset(EnemyGases *);
/* A cloud's contact spheres stand about the cloud's place as its shape, the
   frame of its clip and the camera's turn put them (07ad28). A sphere's
   place is kept from the cloud's place, taken back through the turn it was
   found with, and put out again through another: sn and co are the turn's
   sine and cosine as the cloud's root has them. */
static inline void enemy_gas_sphere_keep(float kept[3],const float center[3],const float place[3],float sn,float co)
{
    float x=center[0]-place[0],z=center[2]-place[2];
    kept[0]=co*x-sn*z;kept[1]=center[1]-place[1];kept[2]=sn*x+co*z;
}
static inline void enemy_gas_sphere_place(float at[3],const float kept[3],const float place[3],float sn,float co)
{
    at[0]=place[0]+co*kept[0]+sn*kept[2];at[1]=place[1]+kept[1];at[2]=place[2]-sn*kept[0]+co*kept[2];
}
/* The contact test asks two things of a sphere (enemycombat.c body_contact):
   whether it is farther from the player's place on one axis than the body's
   reach and its radius, and if not, whether the sum of its radius and a body
   sphere's is more than their distance (0b5f90). These two answer for a
   sphere that was put out from its kept place, with a unit to spare for the
   rounding between that and the exact node: 1 when the test would turn the
   sphere away. Anything that is not a number answers 0. */
#define ENEMY_GAS_SPARE 1.f
static inline int enemy_gas_sphere_far(const float at[3],float radius,const float feet[3],float body)
{
    float reach=body+radius+ENEMY_GAS_SPARE;
    return isfinite(reach) && (fabsf(at[0]-feet[0])>reach || fabsf(at[1]-feet[1])>reach || fabsf(at[2]-feet[2])>reach);
}
static inline int enemy_gas_sphere_apart(const float at[3],float radius,const float (*spheres)[4],int count)
{
    for(int k=0;k<count;k++) {
        if(!(spheres[k][3]>0))continue;
        float x=at[0]-spheres[k][0],y=at[1]-spheres[k][1],z=at[2]-spheres[k][2],sum=spheres[k][3]+radius+ENEMY_GAS_SPARE;
        if(!(x*x+y*y+z*z>sum*sum))return 0;
    }
    return 1;
}
#endif
