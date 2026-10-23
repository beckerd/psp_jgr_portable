#ifndef JGR_TRAFFIC_JOB_H
#define JGR_TRAFFIC_JOB_H
#include "pathworld.h"
/* Isolated outputs: the worker never writes a live task or a collision bank.
   All shipped traffic meshes fit 22 vertices / 18 triangles. Larger future
   descriptors retain the reference path instead of lengthening audio gaps. */
#define TRAFFIC_ME_MESH_LIMIT 32u
#define TRAFFIC_ME_VERTICES 512u
#define TRAFFIC_ME_TRIANGLES 384u
#define TRAFFIC_ME_WORK_BYTES (40u*1024u)
typedef struct {
    PathObject task;
    unsigned motion,node[2],slip_source,nvertices,ntri,body_valid;
    float position[3];int32_t rotation[3];
    float coarse[4],grip[12];
    unsigned integrate,detail,grip_valid;
    unsigned vertex,triangle,surface_ready;
} TrafficMeObject;
typedef struct {
    const Scene *source;const unsigned char *grips,*image;
    uint32_t length,base;unsigned char *const *pages;
    float player[3],radius2; /* preparation hint only; never a collision decision */
    unsigned count,index,phase,context_motion,failed,nvertices,ntri;
    float context_frame;
    PathObject current;
    TrafficMeObject objects[PATHWORLD_CAPACITY] __attribute__((aligned(64)));
    float vertices[TRAFFIC_ME_VERTICES*3] __attribute__((aligned(64)));
    ColTri triangles[TRAFFIC_ME_TRIANGLES] __attribute__((aligned(64)));
} __attribute__((aligned(64))) TrafficMeJob;
/* One root sample, eight-corner bound, <=32 vertex transform, <=32 triangle
   expansion, or towing transform per call. No OS, allocation, VFPU or GU. */
int traffic_job_step(TrafficMeJob *);
unsigned traffic_job_header_bytes(unsigned count);
void traffic_job_grip(const unsigned char *grips,const PathObject *,float matrix[12]);
static inline float traffic_distance2(const float *a,const float *b)
{float d[3];for(int i=0;i<3;i++)d[i]=a[i]-b[i];return (d[0]*d[0]+d[1]*d[1])+d[2]*d[2];}
#endif
