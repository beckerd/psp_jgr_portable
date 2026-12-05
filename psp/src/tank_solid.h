#ifndef JGR_TANK_SOLID_H
#define JGR_TANK_SOLID_H
#include "collide.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* A tank's solid and body, original 0a1824. The solid (1b61b8, made by
 * 0b6750) is three meshes, hull, turret and barrel, each the child of the
 * one before; the body (1b61b4, 0b6d5c) is one box with the contact
 * attribute of its node. The prepared file holds both: no number of theirs
 * is in the source.
 *
 * The original poses the solid on every update that registers it (0b6990
 * -> 0be56c, with the tank's motion and the turret's aim of 0a0bfc). The
 * port makes a tank's world triangles when the tank gets its solid and
 * again only when its place, heading or aim has changed, the aim only
 * while the caller says the player is near enough to touch the tank. The
 * clip's own small movements (the idling hull, the recoil) are left out.
 * A tank that stands costs nothing.
 *
 * The level's surfaces may change only while no other reader walks them
 * (npcs_update_begin): a tank asks for its solid whenever its update runs
 * and the requests are carried out together at that one place. */
#define TANK_SOLID_PARTS 3
#define TANK_SOLID_TRIANGLES 64
#define TANK_SOLID_VERTICES 64
#define TANK_SOLID_SLOTS 16
/* 0a2ff4: a moving tank that has stopped registers its solid inside 50
 * units of the player and poses it inside 70. */
#define TANK_SOLID_REACH 50.f
#define TANK_SOLID_NEAR 70.f
typedef struct TankSolidShape {
    unsigned char triangles,vertices;
    unsigned char first[TANK_SOLID_PARTS+1]; /* each part's first vertex */
    float origin[TANK_SOLID_PARTS][3];       /* each node's place in its parent */
    float local[TANK_SOLID_VERTICES][3];     /* in the node's own frame */
    unsigned char indices[TANK_SOLID_TRIANGLES][3];
    unsigned short info[TANK_SOLID_TRIANGLES][4];
    int attribute;float box[8][3];           /* the body: its contact attribute and corners */
} TankSolidShape;
typedef struct {
    unsigned id;int handle;
    unsigned char asked;
    float place[3],yaw;int aim;
    ColTri *triangles;
} TankSolidSlot;
typedef struct {unsigned id;float place[3],yaw;int aim,follow_aim;} TankSolidAsk;
typedef struct TankSolids {
    Collision *world;
    unsigned posed; /* how often a tank's triangles were made */
    int nasks;
    TankSolidShape shape;
    TankSolidSlot slots[TANK_SOLID_SLOTS];
    TankSolidAsk asks[TANK_SOLID_SLOTS];
} TankSolids;

static inline int tank_solid_shape_load(TankSolidShape *p,const char *path)
{
    memset(p,0,sizeof *p);
    FILE *f=fopen(path ? path:"tank_solid.bin","rb");if(!f)return -1;
    char magic[4];int ok=fread(magic,1,4,f)==4 && !memcmp(magic,"TNK1",4);
    unsigned triangle=0;
    for(int part=0;ok && part<TANK_SOLID_PARTS;part++) {
        unsigned count=0;
        ok=fread(p->origin[part],4,3,f)==3 && fread(&count,4,1,f)==1 && count && count<=TANK_SOLID_TRIANGLES-triangle;
        for(int k=0;ok && k<3;k++)ok=isfinite(p->origin[part][k]);
        p->first[part]=p->vertices;
        for(unsigned i=0;ok && i<count;i++,triangle++) {
            ColTri t;ok=fread(&t,sizeof t,1,f)==1 && !(t.dbl&~3u);
            if(!ok)break;
            memcpy(p->info[triangle],&t.surf,8);
            for(int v=0;ok && v<3;v++) {
                const float *q=t.v+v*3;unsigned j=p->first[part];
                for(int k=0;k<3;k++)if(!isfinite(q[k]))ok=0;
                while(j<p->vertices && memcmp(q,p->local[j],12))j++;
                if(j==p->vertices) {
                    if(j==TANK_SOLID_VERTICES){ok=0;break;}
                    memcpy(p->local[j],q,12);p->vertices++;
                }
                p->indices[triangle][v]=(unsigned char)j;
            }
        }
    }
    p->first[TANK_SOLID_PARTS]=p->vertices;p->triangles=(unsigned char)triangle;
    unsigned attribute=0;
    ok=ok && fread(&attribute,4,1,f)==1 && attribute && attribute<256 && fread(p->box,12,8,f)==8 && fgetc(f)==EOF && !ferror(f);
    fclose(f);
    for(int i=0;ok && i<8;i++)for(int k=0;k<3;k++)if(!isfinite(p->box[i][k]))ok=0;
    if(!ok){memset(p,0,sizeof *p);return -1;}
    p->attribute=(int)attribute;
    return 0;
}
/* World triangles of a tank that stands at `place` with heading `yaw`
 * (radians) and turret angle `aim` (BAM): the hull by the heading, the
 * turret about its own node by the aim as well, the barrel carried by the
 * turret (0a0bfc turns the turret's node and nothing else). */
static inline void tank_solid_pose(const TankSolidShape *p,const float place[3],float yaw,int aim,ColTri *out)
{
    float a=(float)(short)aim*(6.28318530718f/65536.f);
    float sy=sinf(yaw),cy=cosf(yaw),sa=sinf(a),ca=cosf(a);
    float world[TANK_SOLID_VERTICES][3];
    for(int part=0;part<TANK_SOLID_PARTS;part++)for(unsigned v=p->first[part];v<p->first[part+1];v++) {
        float x=p->local[v][0],y=p->local[v][1],z=p->local[v][2];
        if(part==2){x+=p->origin[2][0];y+=p->origin[2][1];z+=p->origin[2][2];}
        if(part) {
            float tx=x*ca+z*sa,tz=z*ca-x*sa;
            x=tx+p->origin[1][0];y+=p->origin[1][1];z=tz+p->origin[1][2];
        }
        x+=p->origin[0][0];y+=p->origin[0][1];z+=p->origin[0][2];
        world[v][0]=place[0]+x*cy+z*sy;world[v][1]=place[1]+y;world[v][2]=place[2]+z*cy-x*sy;
    }
    for(unsigned t=0;t<p->triangles;t++) {
        for(int v=0;v<3;v++)memcpy(out[t].v+v*3,world[p->indices[t][v]],12);
        memcpy(&out[t].surf,p->info[t],8);
    }
}
/* The body's eight corners in the file's order (0b6218's faces expect it). */
static inline void tank_body_corners(const float box[8][3],const float place[3],float yaw,float out[8][3])
{
    float sy=sinf(yaw),cy=cosf(yaw);
    for(int i=0;i<8;i++) {
        out[i][0]=place[0]+box[i][0]*cy+box[i][2]*sy;
        out[i][1]=place[1]+box[i][1];
        out[i][2]=place[2]+box[i][2]*cy-box[i][0]*sy;
    }
}
static inline void tank_solids_free(TankSolids *s)
{
    if(!s)return;
    for(int i=0;i<TANK_SOLID_SLOTS;i++) {
        if(s->slots[i].handle)col_surface_remove(s->world,s->slots[i].handle);
        free(s->slots[i].triangles);
    }
    free(s);
}
static inline TankSolids *tank_solids_load(Collision *world,const char *path)
{
    if(!world)return NULL;
    TankSolids *s=calloc(1,sizeof *s);if(!s)return NULL;
    s->world=world;
    if(tank_solid_shape_load(&s->shape,path)){free(s);return NULL;}
    return s;
}
static inline void tank_solid_drop(TankSolids *s,TankSolidSlot *t)
{col_surface_remove(s->world,t->handle);t->handle=0;t->asked=0;}
/* The solid of tank `id` where it now stands: made when the tank has none,
 * made again when its place or heading changed, or its aim while
 * `follow_aim`. Returns 0 when the tank has no solid afterwards. Changes
 * the level's surfaces: see tank_solids_ask. */
static inline int tank_solids_stand(TankSolids *s,unsigned id,const float place[3],float yaw,int aim,int follow_aim)
{
    if(!s)return 0;
    TankSolidSlot *slot=NULL,*spare=NULL;
    for(int i=0;i<TANK_SOLID_SLOTS;i++) {
        TankSolidSlot *t=s->slots+i;
        if(t->handle){if(t->id==id){slot=t;break;}}
        else if(!spare)spare=t;
    }
    if(slot) {
        slot->asked=1;
        if(!memcmp(slot->place,place,12) && slot->yaw==yaw && (slot->aim==aim || !follow_aim))return 1;
        tank_solid_pose(&s->shape,place,yaw,aim,slot->triangles);s->posed++;
        if(!col_surface_publish(s->world,slot->handle,slot->triangles,NULL,s->shape.triangles)){tank_solid_drop(s,slot);return 0;}
    } else {
        if(!(slot=spare))return 0;
        if(!slot->triangles && !(slot->triangles=malloc(s->shape.triangles*sizeof *slot->triangles)))return 0;
        tank_solid_pose(&s->shape,place,yaw,aim,slot->triangles);s->posed++;
        slot->handle=col_surface_add(s->world,slot->triangles,NULL,s->shape.triangles);
        if(!slot->handle)return 0;
        slot->id=id;slot->asked=1;
    }
    memcpy(slot->place,place,12);slot->yaw=yaw;slot->aim=aim;
    return 1;
}
/* A tank's update: it wants its solid where it stands. Touches nothing
 * but the list of requests. */
static inline void tank_solids_ask(TankSolids *s,unsigned id,const float place[3],float yaw,int aim,int follow_aim)
{
    if(!s)return;
    TankSolidAsk *a=s->asks;
    while(a<s->asks+s->nasks && a->id!=id)a++;
    if(a==s->asks+TANK_SOLID_SLOTS)return;
    if(a==s->asks+s->nasks)s->nasks++;
    a->id=id;memcpy(a->place,place,12);a->yaw=yaw;a->aim=aim;a->follow_aim=follow_aim;
}
/* Carries the requests out: a tank that did not ask since the last time
 * loses its solid. */
static inline void tank_solids_apply(TankSolids *s)
{
    if(!s)return;
    for(int i=0;i<s->nasks;i++) {
        const TankSolidAsk *a=s->asks+i;
        tank_solids_stand(s,a->id,a->place,a->yaw,a->aim,a->follow_aim);
    }
    s->nasks=0;
    for(int i=0;i<TANK_SOLID_SLOTS;i++) {
        TankSolidSlot *t=s->slots+i;
        if(t->handle && !t->asked)tank_solid_drop(s,t);
        t->asked=0;
    }
}
#endif
