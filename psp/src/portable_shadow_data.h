#ifndef JGR_PORTABLE_SHADOW_DATA_H
#define JGR_PORTABLE_SHADOW_DATA_H
#include <stdint.h>
/* Original modifier geometry, never a texture or baked surface colour.
   All disk fields are little endian. Offsets are relative to file start. */
typedef struct {char magic[4];uint32_t stage,sectors,models,placements,off_models,off_placements,size;float light[3],extrusion;} ShadowCityHeader;
typedef struct {uint32_t vertices,nv,indices,ni;float center[3],radius;} ShadowCityModel;
typedef struct {uint16_t sector,model;uint32_t source;float matrix[12];} ShadowCityPlacement;
typedef struct {char magic[4];uint32_t nodes,vertices,indices,off_nodes,off_vertices,off_indices,size;} ShadowPlayerHeader;
typedef struct {int16_t parent;uint16_t eval;float position[3];int32_t angle[3];float scale[3];uint32_t v0,nv,i0,ni,strips;} ShadowPlayerNode;
#define SHADOW_PLAYER_MODELS 16u
#define SHADOW_CITY_MAX_MODELS 128u
#define SHADOW_CITY_MAX_PLACEMENTS 512u
#define SHADOW_CITY_MAX_VERTICES 256u
#define SHADOW_ASSET_MAX_BYTES (512u*1024u)
#endif
