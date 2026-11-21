#ifndef JGR_LEVEL_SHADOW_H
#define JGR_LEVEL_SHADOW_H
#include "portable_shadow_data.h"
#include "charpose.h"
#include "shadow_player_proxy.h"
typedef struct {unsigned first,count;} ShadowTopologyRange;
/* One allocation shared with the ME. SPX1 stores ten slots per skater,
   while the gameplay table also holds the original leg and skate meshes. */
enum { SHADOW_SKATER_PIECES=12 };
enum { SHADOW_CITY_ROTATIONS=3, SHADOW_CITY_ROTATED_VERTICES=96 };
typedef struct {float center[3];unsigned rotation_slot;} ShadowCityPrepared;
/* Compact indices followed by nv byte-sized positions into the original mesh. */
typedef struct {unsigned ni,nv,weld_only:1,closed:1;uint16_t indices[];} ShadowCityMesh;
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
    ShadowCityMesh *city_mesh[SHADOW_CITY_ROTATIONS];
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
int level_shadow_load(LevelShadow *,const char *city,const char *players,unsigned stage);
/* The wall section builder needs the authored city before the PSP fence
   adjustment. Finish the city before publishing it to the shadow worker. */
int level_shadow_load_for_wall_bake(LevelShadow *,const char *city,const char *players,unsigned stage);
void level_shadow_finish_city(LevelShadow *);
void level_shadow_free(LevelShadow *);
/* Meshes passed to this callback are in PSP view space, looking down -Z.
   The callback consumes them synchronously; no pointers survive the call. */
typedef void (*LevelShadowSubmit)(void *,const float (*)[3],unsigned,const uint16_t *,unsigned);
typedef int (*LevelShadowVisible)(void *,const ShadowCityPlacement *);
unsigned level_shadow_city(const LevelShadow *,const float view[16],const float planes[6][4],
    LevelShadowVisible,void *,LevelShadowSubmit,void *);
int level_shadow_player(const LevelShadow *,const Chars *,unsigned model,const CharPose *,
    int motion,float frame,int motion2,float frame2,float blend,int overlay,float overlay_frame,float overlay_blend,
    const float root[16],const float view[16],const float light[3],const float projection[16],LevelShadowSubmit,void *);
#endif
