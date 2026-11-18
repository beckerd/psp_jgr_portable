#ifndef JGR_SHADOW_FRAME_PACKET_H
#define JGR_SHADOW_FRAME_PACKET_H
#include "portable_shadow_data.h"
#include "shadow_clip.h"

/* A single optional frame owns this storage. The GE receives a copy of only
   the used ranges in its normal per-frame arena. All indices share one base. */
#define SHADOW_FRAME_VERTICES 6144u
#define SHADOW_FRAME_INDICES 15360u
#define SHADOW_FRAME_PACKETS 512u
typedef struct {unsigned short first,count;} ShadowFrameRange;
typedef struct {
    unsigned nv,ni,count,city_packets,city_meshes,actor_meshes,clipped,overflow;
    ShadowFrameRange range[SHADOW_FRAME_PACKETS] __attribute__((aligned(64)));
    float vertices[SHADOW_FRAME_VERTICES][3] __attribute__((aligned(64)));
    uint16_t indices[SHADOW_FRAME_INDICES] __attribute__((aligned(64)));
} ShadowFramePackets;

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
