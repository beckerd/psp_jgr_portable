#ifndef JGR_SHADOW_PROXY_DISK_H
#define JGR_SHADOW_PROXY_DISK_H

#include <stddef.h>
#include "portable_shadow_data.h"
#include "shadow_player_proxy.h"

/* Little endian. The fixed header is followed by vertex bindings, triangle
   indices, normal bone indices and float3 normals, in that order. */
typedef struct {
    char magic[4];
    uint32_t size,source_hash,vertices,triangles;
    unsigned char count[SHADOW_PLAYER_MODELS];
    ShadowProxyPiece pieces[SHADOW_PLAYER_MODELS][SHADOW_PROXY_PIECES];
} ShadowProxyDiskHeader;

_Static_assert(sizeof(ShadowProxyPiece)==8 && sizeof(ShadowProxyVertex)==4 &&
               sizeof(ShadowProxyDiskHeader)==1316,"SPX1 disk layout");

static inline uint32_t shadow_proxy_source_hash(const void *data,size_t size)
{
    const unsigned char *bytes=data;
    uint32_t hash=2166136261u;
    for(size_t i=0;i<size;i++)hash=(hash^bytes[i])*16777619u;
    return hash;
}

#endif
