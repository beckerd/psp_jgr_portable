#ifndef JGR_ENEMY_TANK_H
#define JGR_ENEMY_TANK_H
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
/* Stationary Tank: 0a2b00/0a2b60, shared aim/fire 0a2734, recovery
   0a28f4. Uses the same-sized storage as a gun; no per-ped heap growth. */
typedef struct {int state,aim,turn;} EnemyTank;
static inline int enemy_tank_angle(int a)
{return (int16_t)(uint16_t)a;}
static inline int enemy_tank_turn(int from,int to,int cap)
{
    int d=enemy_tank_angle(to-from);
    if(d>cap)d=cap;
    if(d< -cap)d=-cap;
    return enemy_tank_angle(from+d);
}
/* 0a0bfc: the aim turns the turret, the model's second node, and the
   barrel with it. 0baf64 lays clip 2 or 3 at |aim| / 0x6000 over the pose,
   which replaces the clip's own key of that node: a turret that aims does
   not rock with the hull. The clip a tank stands in has no key for the
   turret's angle and its node says to pass the angle over (bit 2 of the
   evaluation word): the aim is a key, so the angle counts. Without an aim
   the pose is left as the clip made it (0a0b22). */
#define ENEMY_TANK_TURRET 1
static inline void enemy_tank_turret(int angles[3],unsigned *evaluation,int aim)
{if(aim){angles[0]=0;angles[1]=aim;angles[2]=0;*evaluation&=~2u;}}
static inline int enemy_tank_tick(EnemyTank *t,unsigned *flags,int leader_attack,
    float distance,int target_yaw,int *yaw,int *animation,float *frame)
{
    int fire=0;
    switch(t->state) {
    case 0:t->state=2;t->aim=t->turn=0;*animation=0;*frame=0;*flags=0x140;break;
    case 2:
        if(*flags&2)t->state=3;
        t->aim=enemy_tank_turn(t->aim,0,0x222);break;
    case 3:
        if(distance<=150.f){*flags&=~2u;break;}
        if(!leader_attack){*flags&=~2u;t->state=2;break;}
        {
            int aim=enemy_tank_angle(target_yaw-*yaw);
            if(abs(aim)<=0x6000) {
                t->turn=0;t->aim=enemy_tank_turn(t->aim,aim,0x222);
                if((*flags&2) && t->aim==aim) {
                    t->state=4;*animation=7;*frame=0;fire=1;
                }
            } else {
                t->turn+=16;if(t->turn>0x222)t->turn=0x222;
                *yaw=enemy_tank_turn(*yaw,target_yaw,t->turn);
            }
        }
        break;
    case 4:if(*animation!=7){t->state=3;*flags&=~2u;}break;
    }
    /* 0a09ec runs after the state (0a1f28): the state sees the end of the
       firing clip on the update after it. */
    if(*animation==7 && *frame>=30.f){*animation=0;*frame=0;}
    return fire;
}
#endif
