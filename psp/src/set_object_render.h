#ifndef JGR_SET_OBJECT_RENDER_H
#define JGR_SET_OBJECT_RENDER_H
#include <math.h>
#include <string.h>
#include <pspgum.h>
#include "stage.h"
#define SET_OBJECT_CAPACITY 96u
/* Replaces 20-byte placement records; fund the added render data and
   alignment from the existing graphics arena. No per-level allocation. */
#define SET_OBJECT_WORK_BYTES (SET_OBJECT_CAPACITY*(96u-20u))
typedef struct {
    int type;float x,y,z,yaw,co,si;
    unsigned short sector;unsigned char resident;
    ScePspFMatrix4 model __attribute__((aligned(16)));
} SetObjectPlacement;
typedef char SetObjectRenderBudget[(sizeof(SetObjectPlacement)==96)?1:-1];
static inline void set_object_prepare(SetObjectPlacement *p,int type,float x,float y,float z,float yaw)
{
    p->type=type;p->x=x;p->y=y;p->z=z;p->yaw=yaw;p->co=cosf(yaw);p->si=sinf(yaw);
    p->sector=0;p->resident=1;
    /* Same SDK math as sceGumTranslate/RotateY, without changing the live
       matrix stack while a mission replaces its placement records. */
    ScePspFVector3 position={x,y,z};
    gumLoadIdentity(&p->model);gumTranslate(&p->model,&position);gumRotateY(&p->model,yaw);
}
static inline void set_object_model(const SetObjectPlacement *p,float model[16])
{
    /* Keep the original scalar clip transform separate from SDK rounding. */
    memset(model,0,16*sizeof *model);model[5]=model[15]=1.f;
    model[0]=model[10]=p->co;model[2]=p->si;model[8]=-p->si;
    model[3]=p->x;model[7]=p->y;model[11]=p->z;
}
static inline int set_object_visible(const Stage *s,int oi,const SetObjectPlacement *p,const float planes[6][4])
{
    const JgsObj *o=s->obj+oi;
    float wx=p->co*o->cx+p->si*o->cz+p->x,wy=o->cy+p->y,wz=-p->si*o->cx+p->co*o->cz+p->z;
    for(int i=0;i<6;i++)if(planes[i][0]*wx+planes[i][1]*wy+planes[i][2]*wz+planes[i][3]<-o->r)return 0;
    return 1;
}
#endif
