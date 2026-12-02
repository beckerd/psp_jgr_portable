#ifndef JGR_NPC_VEHICLE_COLLISION_H
#define JGR_NPC_VEHICLE_COLLISION_H
#include "collide.h"
#include "source_trs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Original parked vehicle solids. 0aed90 gives the Benz task +ac through
 * 1b644c -> ENEMY027; 0929bc gives the formation patrol car 1b6258 and the
 * bus 1b6270, both in ENEMY021. Fixed topology and authored surface/mask/
 * strip winding; no render mesh or guessed body box. A Benz that drives a
 * route (group type 14) registers the same 1b644c once it has parked
 * (0ad9c8); see npc_vehicle_collision_route. */
enum {NPC_SOLID_BENZ,NPC_SOLID_CAR,NPC_SOLID_BUS,NPC_SOLID_KINDS};
#define NPC_BENZ_TRIANGLES 32
#define NPC_BENZ_VERTICES 18
#define NPC_VEHICLE_TRIANGLES NPC_BENZ_TRIANGLES /* the largest of the three */
#define NPC_VEHICLE_VERTICES NPC_BENZ_VERTICES
static const struct {const char *path;unsigned char triangles,vertices;} npc_vehicle_solids[NPC_SOLID_KINDS]={
    {"policebenz.col",NPC_BENZ_TRIANGLES,NPC_BENZ_VERTICES},{"policecar.col",26,16},{"policebus.col",10,8}};
#ifndef NPC_VEHICLE_POINT
#define NPC_VEHICLE_POINT source_point
#endif
typedef struct {
    unsigned char triangles,vertices;
    float local[NPC_VEHICLE_VERTICES][3];
    unsigned char indices[NPC_VEHICLE_TRIANGLES][3];
    unsigned short info[NPC_VEHICLE_TRIANGLES][4];
} NpcVehicleSolid;
typedef struct {
    int actor,handle;
    ColTri *triangles;
    const NpcVehicleSolid *solid;
} NpcVehicleSurface;
struct NpcVehicleCollision {
    Collision *world;int count,error,dirty,routed;
    NpcVehicleSolid *solids[NPC_SOLID_KINDS];
    NpcVehicleSurface cars[];
};
static inline void npc_vehicle_collision_free(NpcVehicleCollision *s)
{
    if(!s)return;
    for(int i=0;i<s->count;i++) {
        if(s->cars[i].handle)col_surface_remove(s->world,s->cars[i].handle);
        free(s->cars[i].triangles);
    }
    for(int k=0;k<NPC_SOLID_KINDS;k++)free(s->solids[k]);
    free(s);
}
static inline NpcVehicleCollision *npc_vehicle_collision_load(Collision *world,int count)
{
    if(!world || count<=0 || count>COL_SURFACE_CAPACITY)return NULL;
    NpcVehicleCollision *s=calloc(1,sizeof *s+(size_t)count*sizeof s->cars[0]);
    if(!s)return NULL;
    s->world=world;s->count=count;
    return s;
}
/* Keep one shared indexed prototype per kind of vehicle. Original 0b6750
 * transforms the unique vertices only when the vehicle task is created;
 * mission-bank records which never spawn need neither world triangles nor
 * transforms. A kind the bank does not place is never read. */
static inline const NpcVehicleSolid *npc_vehicle_collision_solid(NpcVehicleCollision *s,int kind,const char *path)
{
    if(!s || kind<0 || kind>=NPC_SOLID_KINDS)return NULL;
    if(s->solids[kind])return s->solids[kind];
    unsigned triangles=npc_vehicle_solids[kind].triangles,vertices=npc_vehicle_solids[kind].vertices;
    FILE *f=fopen(path ? path:npc_vehicle_solids[kind].path,"rb");if(!f)return NULL;
    unsigned header[4];ColTri local[NPC_VEHICLE_TRIANGLES];
    int valid=fread(header,1,16,f)==16 && !memcmp(header,"COL1",4) &&
        header[1]==triangles && !header[2] && !header[3] &&
        fread(local,sizeof local[0],triangles,f)==triangles && fgetc(f)==EOF && !ferror(f);
    fclose(f);if(!valid)return NULL;
    NpcVehicleSolid *p=calloc(1,sizeof *p);if(!p)return NULL;
    p->triangles=(unsigned char)triangles;
    for(unsigned i=0;i<triangles;i++) {
        if(local[i].dbl&~3u){free(p);return NULL;}
        memcpy(p->info[i],&local[i].surf,8);
        for(int v=0;v<3;v++) {
            const float *q=local[i].v+v*3;unsigned j=0;
            for(int k=0;k<3;k++)if(!isfinite(q[k])){free(p);return NULL;}
            while(j<p->vertices && memcmp(q,p->local[j],12))j++;
            if(j==p->vertices) {
                if(j==vertices){free(p);return NULL;}
                memcpy(p->local[j],q,12);p->vertices++;
            }
            p->indices[i][v]=(unsigned char)j;
        }
    }
    if(p->vertices!=vertices){free(p);return NULL;}
    return s->solids[kind]=p;
}
static inline int npc_vehicle_collision_bind(NpcVehicleCollision *s,int i,int actor,int kind,const char *path)
{
    if(!s || i<0 || i>=s->count)return -1;
    const NpcVehicleSolid *solid=npc_vehicle_collision_solid(s,kind,path);if(!solid)return -1;
    s->cars[i].actor=actor;s->cars[i].solid=solid;
    return 0;
}
static inline int npc_vehicle_collision_active(NpcVehicleCollision *s,int i,int active,const float matrix[16])
{
    NpcVehicleSurface *o=s->cars+i;const NpcVehicleSolid *p=o->solid;
    if(active && !o->handle) {
        if(s->error)return 0;
        if(!matrix || !p)return 0;
        o->triangles=malloc(p->triangles*sizeof *o->triangles);if(!o->triangles){s->error=1;return 0;}
        float transformed[NPC_VEHICLE_VERTICES][3];
        for(unsigned v=0;v<p->vertices;v++)NPC_VEHICLE_POINT(matrix,p->local[v],transformed[v]);
        for(unsigned t=0;t<p->triangles;t++) {
            for(int v=0;v<3;v++)memcpy(o->triangles[t].v+v*3,transformed[p->indices[t][v]],12);
            memcpy(&o->triangles[t].surf,p->info[t],8);
        }
        o->handle=col_surface_add(s->world,o->triangles,NULL,p->triangles);
        if(!o->handle){free(o->triangles);o->triangles=NULL;s->error=1;return 0;}
    } else if(!active && o->handle) {
        col_surface_remove(s->world,o->handle);o->handle=0;free(o->triangles);o->triangles=NULL;
    }
    return !active || o->handle!=0;
}
/* A set for route vehicles: at most 32 slots, every one bound to the Benz
 * solid at load so that nothing is read while the game runs. A slot's actor
 * word is the id of the vehicle that holds it. */
static inline NpcVehicleCollision *npc_vehicle_collision_route_load(Collision *world,int count,const char *path)
{
    if(count>32)return NULL;
    NpcVehicleCollision *s=npc_vehicle_collision_load(world,count);if(!s)return NULL;
    for(int i=0;i<count;i++)if(npc_vehicle_collision_bind(s,i,0,NPC_SOLID_BENZ,path)){npc_vehicle_collision_free(s);return NULL;}
    return s;
}
/* Keep exactly the listed parked vehicles registered. Vehicles come and go
 * with their groups; `place` is asked for the matrix of one that is new.
 * With nothing parked and nothing registered this is one comparison. */
static inline int npc_vehicle_collision_route(NpcVehicleCollision *s,const unsigned short *ids,int count,
    void (*place)(void *,int,float [16]),void *context)
{
    if(!s || (!count && !s->routed))return 0;
    unsigned kept=0;int live=0;
    for(int i=0;i<count;i++) {
        int slot=-1,spare=-1;
        for(int k=0;k<s->count;k++) {
            if(!s->cars[k].handle){if(spare<0)spare=k;}
            else if(s->cars[k].actor==(int)ids[i]){slot=k;break;}
        }
        if(slot<0) {
            if(spare<0){s->error=1;continue;}
            float matrix[16];place(context,i,matrix);
            if(!npc_vehicle_collision_active(s,spare,1,matrix))continue;
            s->cars[spare].actor=(int)ids[i];slot=spare;
        }
        kept|=1u<<slot;live++;
    }
    for(int k=0;k<s->count;k++)if(s->cars[k].handle && !(kept&1u<<k))npc_vehicle_collision_active(s,k,0,NULL);
    s->routed=live;
    return live;
}
#endif
