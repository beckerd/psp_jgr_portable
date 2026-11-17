#ifndef JGR_PROP_RENDER_JOB_H
#define JGR_PROP_RENDER_JOB_H
#include <stddef.h>
#include "charpose.h"
#include "source_light.h"
#define PROP_ME_BONES 64u
#define PROP_ME_BATCHES 32u
#define PROP_ME_VERTICES 1024u
typedef struct {float u,v;unsigned color;float x,y,z;} PropMeVertex;
typedef struct {
    Chars bank;CharLight light;float root[16],frame;int motion;unsigned model;
    unsigned batches[PROP_ME_BATCHES],offsets[PROP_ME_BATCHES],count,vertices;
    /* Zero retains the ordinary whole-model path. Prepared sign geometry
       supplies only the vertex owners and their ancestors. */
    unsigned bone_mask[2];
    /* Prepared signs retain offline colors/UVs; only positions change. */
    unsigned geometry_only;
    /* Worker-owned after publication, including all intermediate scratch. */
    unsigned phase,bone,batch,vertex;
    CharSampleCursor cursor;SourceNormalPalette palette;
    float direction[3],rgb[3],local[PROP_ME_BONES][3];unsigned char valid[PROP_ME_BONES/8];
    float mats[PROP_ME_BONES][16] __attribute__((aligned(64)));
    PropMeVertex output[PROP_ME_VERTICES] __attribute__((aligned(64)));
} __attribute__((aligned(64))) PropMeJob;
int prop_render_step(PropMeJob *);
#endif
