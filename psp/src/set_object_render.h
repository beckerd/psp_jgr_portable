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
    unsigned short sector;unsigned char resident,tilted;
    ScePspFMatrix4 model __attribute__((aligned(16)));
} SetObjectPlacement;
typedef char SetObjectRenderBudget[(sizeof(SetObjectPlacement)==96)?1:-1];
static inline void set_object_prepare(SetObjectPlacement *p,int type,float x,float y,float z,float yaw)
{
    p->type=type;p->x=x;p->y=y;p->z=z;p->yaw=yaw;p->co=cosf(yaw);p->si=sinf(yaw);
    p->sector=0;p->resident=1;p->tilted=0;
    /* Same SDK math as sceGumTranslate/RotateY, without changing the live
       matrix stack while a mission replaces its placement records. */
    ScePspFVector3 position={x,y,z};
    gumLoadIdentity(&p->model);gumTranslate(&p->model,&position);gumRotateY(&p->model,yaw);
}
/* The collision transform is row-major. GU reads the same transform as
   four columns. Publish it only when the suspension changes angle. */
static inline void set_object_gu_matrix(ScePspFMatrix4 *out,const float matrix[16])
{
    float columns[16];
    for(int row=0;row<4;row++)for(int col=0;col<4;col++)columns[col*4+row]=matrix[row*4+col];
    memcpy(out,columns,sizeof columns);
}
static inline void set_object_pose(SetObjectPlacement *p,const float matrix[16])
{
    set_object_gu_matrix(&p->model,matrix);
    p->tilted=matrix[5]!=1.f || matrix[1]!=0.f || matrix[4]!=0.f || matrix[6]!=0.f || matrix[9]!=0.f;
    if(!p->tilted){p->co=matrix[0];p->si=matrix[2];}
}
static inline void set_object_model(const SetObjectPlacement *p,float model[16])
{
    if(p->tilted) {
        float columns[16];memcpy(columns,&p->model,sizeof columns);
        for(int row=0;row<4;row++)for(int col=0;col<4;col++)model[row*4+col]=columns[col*4+row];
        return;
    }
    /* Keep the original scalar clip transform separate from SDK rounding. */
    memset(model,0,16*sizeof *model);model[5]=model[15]=1.f;
    model[0]=model[10]=p->co;model[2]=p->si;model[8]=-p->si;
    model[3]=p->x;model[7]=p->y;model[11]=p->z;
}
typedef struct {float center[3],extent[3];} SetObjectBounds;
/* One conservative world box per static placement. Include both detail models
   and their ground shadow geometry. A simulated or instanced model requires
   different bounds; failure leaves the placement eligible for drawing. */
static inline void set_object_bounds(SetObjectBounds *out,const Stage *s,const SetObjectPlacement *p)
{
    *out=(SetObjectBounds){.extent={-1.f,0.f,0.f}};
    unsigned types=s->h->n_obj/2;
    if((s->h->n_obj&1) || (unsigned)p->type>=types)return;
    float lo[3]={INFINITY,INFINITY,INFINITY},hi[3]={-INFINITY,-INFINITY,-INFINITY};
    float model[16];memcpy(model,&p->model,sizeof model);
    for(unsigned lod=0;lod<2;lod++){
        unsigned id=(unsigned)p->type+lod*types;const JgsObj *o=s->obj+id;
        if(stage_object_instance(s,id) || (o->flags&JGS_O_INSTANCE))return;
        for(unsigned b=o->first_batch;b<o->first_batch+o->n_batch;b++){
            const JgsBatch *batch=s->batch+b;const JgsVert *vertices=stage_batch_vertices(s,batch);
            for(unsigned i=0;i<batch->n_vert;i++){
                const JgsVert *v=vertices+i;
                for(unsigned k=0;k<3;k++){
                    float world=model[k]*v->x+model[k+4]*v->y+model[k+8]*v->z+model[k+12];
                    if(!isfinite(world))return;
                    if(world<lo[k])lo[k]=world;
                    if(world>hi[k])hi[k]=world;
                }
            }
        }
    }
    if(lo[0]>hi[0])return;
    for(unsigned k=0;k<3;k++){
        out->center[k]=(hi[k]+lo[k])*.5f;
        out->extent[k]=(hi[k]-lo[k])*.5f+.1f;
    }
}
static inline int set_object_visible(const Stage *s,int oi,const SetObjectPlacement *p,const float planes[6][4])
{
    const JgsObj *o=s->obj+oi;
    float wx,wy,wz;
    if(p->tilted) {
        float m[16];memcpy(m,&p->model,sizeof m);
        wx=m[0]*o->cx+m[4]*o->cy+m[8]*o->cz+m[12];
        wy=m[1]*o->cx+m[5]*o->cy+m[9]*o->cz+m[13];
        wz=m[2]*o->cx+m[6]*o->cy+m[10]*o->cz+m[14];
    } else {
        wx=p->co*o->cx+p->si*o->cz+p->x;wy=o->cy+p->y;wz=-p->si*o->cx+p->co*o->cz+p->z;
    }
    for(int i=0;i<6;i++)if(planes[i][0]*wx+planes[i][1]*wy+planes[i][2]*wz+planes[i][3]<-o->r)return 0;
    return 1;
}
#endif
