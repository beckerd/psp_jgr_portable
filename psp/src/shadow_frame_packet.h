#ifndef JGR_SHADOW_FRAME_PACKET_H
#define JGR_SHADOW_FRAME_PACKET_H
#include "portable_shadow_data.h"
#include "shadow_clip.h"

/* A single optional frame owns this storage. The GE receives a copy of only
   the used ranges in its normal per-frame arena. All indices share one base. */
#define SHADOW_FRAME_VERTICES 6144u
#define SHADOW_FRAME_INDICES 15360u
#define SHADOW_FRAME_PACKETS 512u
#define SHADOW_FRAME_ACTORS 5u /* player plus four rival slots */
typedef struct {unsigned short first,count;unsigned char caster,pieces;} ShadowFrameRange;
typedef struct {
    unsigned nv,ni,count,city_packets,city_meshes,actor_meshes,clipped,overflow;
    unsigned max_ranges,max_vertices,max_indices;
    ShadowFrameRange range[SHADOW_FRAME_PACKETS] __attribute__((aligned(64)));
    float vertices[SHADOW_FRAME_VERTICES][3] __attribute__((aligned(64)));
    uint16_t indices[SHADOW_FRAME_INDICES] __attribute__((aligned(64)));
} ShadowFramePackets;
typedef struct {
    unsigned nv,ni,count,city_packets,city_meshes,actor_meshes,clipped;
    const ShadowFrameRange *range;
    const float (*vertices)[3];
    const uint16_t *indices;
} ShadowPacketView;
static inline ShadowPacketView shadow_packet_view(const ShadowFramePackets *p)
{
    return (ShadowPacketView){p->nv,p->ni,p->count,p->city_packets,p->city_meshes,p->actor_meshes,
                              p->clipped,p->range,p->vertices,p->indices};
}

typedef struct {
    ShadowClip clip;
    float vertices[SHADOW_CITY_MAX_VERTICES][3];
    uint16_t indices[3072],remap[SHADOW_CITY_MAX_VERTICES];
    unsigned char codes[SHADOW_CITY_MAX_VERTICES];
    unsigned position,count,first,group,previous_group,actor,continuation,all_outside;
} ShadowPacketBuilder;

void shadow_packet_begin(ShadowPacketBuilder *,ShadowFramePackets *,const float projection[16]);
void shadow_packet_source(ShadowPacketBuilder *,ShadowFramePackets *,unsigned actor,unsigned group,
                          int continuation,const float (*)[3],unsigned,const uint16_t *,unsigned);
void shadow_packet_step(ShadowPacketBuilder *,ShadowFramePackets *);
#endif
