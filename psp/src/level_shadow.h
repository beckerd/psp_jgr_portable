#ifndef JGR_LEVEL_SHADOW_H
#define JGR_LEVEL_SHADOW_H
#include "portable_shadow_data.h"
#include "shadow_city_lod_disk.h"
#include "charpose.h"
#include "shadow_player_proxy.h"
typedef struct {unsigned first,count;} ShadowTopologyRange;
/* One allocation shared with the ME. SPX1 stores ten slots per skater,
   while the gameplay table also holds the original leg and skate meshes. */
enum { SHADOW_SKATER_PIECES=12 };
enum { SHADOW_CITY_ROTATIONS=3, SHADOW_CITY_ROTATED_VERTICES=96 };
typedef struct {float center[3];unsigned rotation_slot;} ShadowCityPrepared;
typedef struct {
    unsigned bytes,vertices,triangles,stride;
    unsigned char count[SHADOW_PLAYER_MODELS];
    ShadowProxyVertex *vertex;
    unsigned char (*triangle)[3],*normal_bone;
    float (*normal)[3];
    ShadowProxyPiece pieces[];
} LevelShadowProxy;
typedef struct {
    unsigned char *city_image,*player_image;
    const ShadowCityHeader *city;
    const ShadowCityModel *models;
    const ShadowCityPlacement *placements;
    ShadowCityPrepared *city_prepared;
    const ShadowCityLodHeader *city_lods;
    unsigned city_finished;
    /* Original-order Shibuya portal owners. Zero second means independent meshes. */
    unsigned short shared_city_first,shared_city_second;
    /* Every model vertex is referenced at least once in its index list. */
    uint32_t dense_city_models[(SHADOW_CITY_MAX_MODELS+31)/32];
    const ShadowPlayerHeader *player;
    const uint32_t (*ranges)[2];
    const ShadowPlayerNode *nodes;
    const float (*vertices)[3];
    const int16_t *strips;
    ShadowTopologyRange *topology;
    unsigned char (*triangles)[3];
    float (*normals)[3];
    unsigned topology_bytes;
    LevelShadowProxy *proxy;
} LevelShadow;
enum { SHADOW_CITY_MIDDLE_MIN_DEPTH=16 };
static inline int shadow_city_has_tiers(const ShadowCityLodHeader *bank,unsigned model)
{
    if(!bank)return 0;
    const ShadowCityLodModel *row=(const ShadowCityLodModel *)(bank+1)+model;
    return row->near_mesh!=row->middle_mesh || row->near_mesh!=row->distant_mesh;
}
static inline float shadow_city_center_depth(const float view[16],const float center[3])
{
    return -(view[8]*center[0]+view[9]*center[1]+view[10]*center[2]+view[11]);
}
/* Shared rotations use exact depth endpoints before translation. Independent
   placements can select conservatively from their existing bounding spheres. */
static inline void shadow_city_linear_depth(const float row[4],const float (*v)[3],unsigned nv,float bounds[2])
{
    float low=row[0]*v[0][0]+row[1]*v[0][1]+row[2]*v[0][2],high=low;
    for(unsigned j=1;j<nv;j++) {
        float z=row[0]*v[j][0]+row[1]*v[j][1]+row[2]*v[j][2];
        if(z<low)low=z;
        if(z>high)high=z;
    }
    bounds[0]=low;bounds[1]=high;
}
/* All three offsets exist for each model, even when the tiers share a mesh.
   Use the closest prepared surface whenever the far clipping fan is involved. */
static inline const ShadowCityMesh *shadow_city_view_mesh(const ShadowCityLodHeader *bank,unsigned model,
    float center_depth,float radius,float far_depth,float nearest,float farthest)
{
    if(!bank)return NULL;
    const ShadowCityLodModel *models=(const void *)(bank+1);
    const ShadowCityLodModel *lod=models+model;
    unsigned offset=lod->near_mesh;
    if(far_depth>0.f && center_depth+radius+64.f<far_depth && center_depth>radius+128.f)
        offset=lod->distant_mesh;
    else if(farthest+64.f<far_depth && far_depth>0.f && nearest>SHADOW_CITY_MIDDLE_MIN_DEPTH)
        offset=lod->middle_mesh;
    return (const void *)((const unsigned char *)bank+offset);
}
int level_shadow_load(LevelShadow *,const char *city,const char *players,unsigned stage);
/* The wall section builder needs the authored city before the PSP fence
   adjustment. Finish the city before publishing it to the shadow worker. */
int level_shadow_load_for_wall_bake(LevelShadow *,const char *city,const char *players,unsigned stage);
#ifndef __PSP__
int level_shadow_load_reference(LevelShadow *,const char *city,const char *players,unsigned stage,int finish);
#endif
void level_shadow_finish_city(LevelShadow *);
void level_shadow_free(LevelShadow *);
/* Meshes passed to this callback are in PSP view space, looking down -Z.
   The callback consumes them synchronously; no pointers survive the call. */
typedef void (*LevelShadowSubmit)(void *,const float (*)[3],unsigned,const uint16_t *,unsigned);
typedef int (*LevelShadowVisible)(void *,const ShadowCityPlacement *);
unsigned level_shadow_city(const LevelShadow *,const float view[16],const float planes[6][4],
    LevelShadowVisible,void *,LevelShadowSubmit,void *);
/* Synchronous current-camera repair uses the same guarded meshes as the worker. */
unsigned level_shadow_city_render(const LevelShadow *,const float view[16],const float planes[6][4],float far_depth,
    LevelShadowVisible,void *,LevelShadowSubmit,void *);
int level_shadow_player(const LevelShadow *,const Chars *,unsigned model,const CharPose *,
    int motion,float frame,int motion2,float frame2,float blend,int overlay,float overlay_frame,float overlay_blend,
    const float root[16],const float view[16],const float light[3],const float projection[16],LevelShadowSubmit,void *);
#endif
