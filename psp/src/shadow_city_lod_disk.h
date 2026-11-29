#ifndef JGR_SHADOW_CITY_LOD_DISK_H
#define JGR_SHADOW_CITY_LOD_DISK_H
#include <stdint.h>

/* CSL1 uses little-endian, four-byte-aligned records. Offsets are relative
   to the start of the file. Multiple tiers may reference the same record. */
typedef struct {
    char magic[4];
    uint32_t stage, models, size, source_hash;
} ShadowCityLodHeader;

typedef struct { uint32_t near_mesh, middle_mesh, distant_mesh; } ShadowCityLodModel;

enum { SHADOW_CITY_MESH_CLOSED = 1 };
/* The indices into the compact mesh are followed by nv unsigned bytes
   mapping the compact vertices back to the parent model's coordinates. */
typedef struct { uint32_t ni, nv, flags; uint16_t indices[]; } ShadowCityMesh;

static inline uint32_t shadow_city_source_hash(const unsigned char *source, unsigned size)
{
    uint32_t hash = 2166136261u;
    for (unsigned i = 0; i < size; ++i)
        hash = (hash ^ source[i]) * 16777619u;
    return hash;
}
#endif
