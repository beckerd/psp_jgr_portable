#ifndef JGR_LEVEL_SHADOW_H
#define JGR_LEVEL_SHADOW_H
#include "portable_shadow_data.h"
#include "charpose.h"
#include "shadow_player_proxy.h"
typedef struct {unsigned first,count;} ShadowTopologyRange;
typedef struct {
    unsigned char *city_image,*player_image;
    const ShadowCityHeader *city;
    const ShadowCityModel *models;
    const ShadowCityPlacement *placements;
    const ShadowPlayerHeader *player;
    const uint32_t (*ranges)[2];
    const ShadowPlayerNode *nodes;
    const float (*vertices)[3];
    const int16_t *strips;
    ShadowTopologyRange *topology;
    unsigned char (*triangles)[3];
    float (*normals)[3];
    unsigned topology_bytes;
    ShadowPlayerProxy *proxy;
} LevelShadow;
int level_shadow_load(LevelShadow *,const char *city,const char *players,unsigned stage);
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
