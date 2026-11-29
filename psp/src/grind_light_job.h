#ifndef JGR_GRIND_LIGHT_JOB_H
#define JGR_GRIND_LIGHT_JOB_H
#include <stdint.h>
#include "stage.h"
#include "object_view.h"

enum { GRIND_LIGHT_GROUPS=13,GRIND_LIGHT_OBJECTS=47,GRIND_LIGHT_RUNS=192,GRIND_LIGHT_VERTICES=512 };
typedef struct {unsigned first,count,texture,period,times[8];float position[3];unsigned source_flags;} GrindLight;
typedef struct {unsigned short first,count;unsigned char bias,expanded;} GrindLightRun;
typedef struct {unsigned short first_run,run_count;} GrindLightBatch;
typedef struct GrindLightJob {
    const Stage *stage;
    float clip[16];
    unsigned has_clip,depth_bias,count,widen_sides;
    ObjectView medium;
    GrindLight sources[GRIND_LIGHT_GROUPS];
    unsigned clocks[GRIND_LIGHT_GROUPS];
    /* When count is zero the caller supplies already-admitted objects.
       Production builds derive this mask and the texel offsets on the ME. */
    uint64_t objects;
    unsigned char admit[GRIND_LIGHT_GROUPS],offset[GRIND_LIGHT_GROUPS];
    signed char object_mask[GRIND_LIGHT_OBJECTS],batch_mask[GRIND_LIGHT_OBJECTS];
    unsigned char ready[GRIND_LIGHT_OBJECTS];
    GrindLightBatch batches[GRIND_LIGHT_OBJECTS];
    unsigned run_count,vertex_count;
    GrindLightRun runs[GRIND_LIGHT_RUNS];
    JgsVert vertices[GRIND_LIGHT_VERTICES];
    unsigned phase,next,batch,index,vertex,first_run,first_vertex;
    unsigned char codes[256];
    float planes[6][4],guard[6][4];
} GrindLightJob;

void stage_grind_lights_offer(Stage *,const float clip[16],const ObjectView *medium,
                              const GrindLight *sources,const unsigned *clocks,unsigned count);
const GrindLightJob *stage_grind_lights_view(const Stage *);
int grind_light_step(GrindLightJob *job);
#endif
