#ifndef JGR_NPC_VEHICLE_COLLISION_H
#define JGR_NPC_VEHICLE_COLLISION_H
#include "collide.h"
#include "source_trs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Original Benz solid tree, 1b644c -> ENEMY027. Fixed topology and authored
 * surface/mask/strip winding; no render mesh or guessed body box. */
#define NPC_BENZ_TRIANGLES 32
#define NPC_BENZ_VERTICES 18
#ifndef NPC_VEHICLE_POINT
#define NPC_VEHICLE_POINT source_point
#endif
typedef struct {
    int actor,handle;
    ColTri *triangles;
} NpcVehicleSurface;
struct NpcVehicleCollision {
    Collision *world;int count,error,dirty;unsigned vertices;
    float local[NPC_BENZ_VERTICES][3];
    unsigned char indices[NPC_BENZ_TRIANGLES][3];
    unsigned short info[NPC_BENZ_TRIANGLES][4];
    NpcVehicleSurface cars[];
};
static inline void npc_vehicle_collision_free(NpcVehicleCollision *s)
{
    if(!s)return;
    for(int i=0;i<s->count;i++) {
        if(s->cars[i].handle)col_surface_remove(s->world,s->cars[i].handle);
        free(s->cars[i].triangles);
    }
    free(s);
}
static inline NpcVehicleCollision *npc_vehicle_collision_load(Collision *world,const char *path,int count)
{
    if(!world || count<=0 || count>COL_SURFACE_CAPACITY)return NULL;
    FILE *f=fopen(path,"rb");if(!f)return NULL;
    unsigned header[4];ColTri local[NPC_BENZ_TRIANGLES];
    int valid=fread(header,1,16,f)==16 && !memcmp(header,"COL1",4) &&
        header[1]==NPC_BENZ_TRIANGLES && !header[2] && !header[3] &&
        fread(local,1,sizeof local,f)==sizeof local && fgetc(f)==EOF && !ferror(f);
    fclose(f);if(!valid)return NULL;
    NpcVehicleCollision *s=calloc(1,sizeof *s+(size_t)count*sizeof s->cars[0]);
    if(!s)return NULL;
    s->world=world;s->count=count;
    /* Keep one shared indexed prototype. Original 0b6750 transforms the
     * 18 unique vertices only when the car task is created; mission-bank
     * records which never spawn need neither world triangles nor transforms. */
    for(int i=0;i<NPC_BENZ_TRIANGLES;i++) {
        if(local[i].dbl&~3u){npc_vehicle_collision_free(s);return NULL;}
        memcpy(s->info[i],&local[i].surf,8);
        for(int v=0;v<3;v++) {
            const float *p=local[i].v+v*3;unsigned j=0;
            for(int k=0;k<3;k++)if(!isfinite(p[k])){npc_vehicle_collision_free(s);return NULL;}
            while(j<s->vertices && memcmp(p,s->local[j],12))j++;
            if(j==s->vertices) {
                if(j==NPC_BENZ_VERTICES){npc_vehicle_collision_free(s);return NULL;}
                memcpy(s->local[j],p,12);s->vertices++;
            }
            s->indices[i][v]=(unsigned char)j;
        }
    }
    if(s->vertices!=NPC_BENZ_VERTICES){npc_vehicle_collision_free(s);return NULL;}
    return s;
}
static inline int npc_vehicle_collision_active(NpcVehicleCollision *s,int i,int active,const float matrix[16])
{
    NpcVehicleSurface *o=s->cars+i;
    if(active && !o->handle) {
        if(s->error)return 0;
        if(!matrix)return 0;
        o->triangles=malloc(NPC_BENZ_TRIANGLES*sizeof *o->triangles);if(!o->triangles){s->error=1;return 0;}
        float transformed[NPC_BENZ_VERTICES][3];
        for(unsigned v=0;v<s->vertices;v++)NPC_VEHICLE_POINT(matrix,s->local[v],transformed[v]);
        for(int t=0;t<NPC_BENZ_TRIANGLES;t++) {
            for(int v=0;v<3;v++)memcpy(o->triangles[t].v+v*3,transformed[s->indices[t][v]],12);
            memcpy(&o->triangles[t].surf,s->info[t],8);
        }
        o->handle=col_surface_add(s->world,o->triangles,NULL,NPC_BENZ_TRIANGLES);
        if(!o->handle){free(o->triangles);o->triangles=NULL;s->error=1;return 0;}
    } else if(!active && o->handle) {
        col_surface_remove(s->world,o->handle);o->handle=0;free(o->triangles);o->triangles=NULL;
    }
    return !active || o->handle!=0;
}
#endif
