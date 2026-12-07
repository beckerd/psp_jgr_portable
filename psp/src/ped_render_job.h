#ifndef JGR_PED_RENDER_JOB_H
#define JGR_PED_RENDER_JOB_H
#include "charpose.h"
#include "charanim_scope.h"
#include "char_ped_native.h"
#include <stddef.h>
#define PED_NATIVE_MAX_POSITIONS 256u
#define PED_NATIVE_MAX_VERTICES 512u
#define PED_NATIVE_MAX_GROUPS 128u
#define PED_NATIVE_MAX_INDICES 2048u
typedef struct {float x,y,z,w;} PedNativePoint;
typedef struct {unsigned u,v,color;unsigned short position,position_offset;} PedNativeAttribute;
typedef struct {unsigned short owner,first,count,pad;} PedNativeRun;
typedef struct {
    unsigned short npositions,nvertices,ngroups,nindices,nruns,source_vertices,nbones,index_bytes;
    unsigned positions,attributes,runs,groups,indices,materials,bytes;
} PedNativePlan;

/* Street people the second processor draws per frame; the rest are posed on
   the main CPU. No.540's wire crows put up to 68 in view at once, and a count
   on the PSP in Kogane saw 108 street people go to the drawer in one frame. */
#define PED_ME_MAX_ACTORS 110u
#define PED_ME_GROUP_WORDS 17u
#define PED_ME_MAX_BONES 64u
/* Texture descriptors are compiled into the pinned model plan. */
typedef struct {
    const void *palette,*pixels[2];unsigned short width[2],height[2],wrap;
    unsigned char clut_blocks[2];
} PedMeMaterial;
typedef struct {
    const unsigned char *plan;const Chars *bank;
    unsigned char *out;unsigned *commands;
    float x,y,z,yaw,frame,opacity;int motion;unsigned model;
    CharPedestrianAnimation animation;unsigned street;
    unsigned visible,lod,draws,triangles,indices,vertices,hull_triangles,command_words,occlusion;
} PedMeEntry;
typedef struct {
    float root[16],planes[6][4],view[16],focal;
    CharSampleCursor cursor;CharPedOcclusionQuery occlusion;void *occlusion_context;
    unsigned count,next,phase,bone,run,point,vertex,group,words;
    int have_planes,have_view;
    float texture_px_per_unit; /* Zero disables both detail tiers. */
    int nohull,nocull,hullcw;
    int texture_on,cull_on,front_face,last_texture;
    unsigned texture_binds,source_texels,lod_texels,texture_fallbacks;
    PedMeEntry entry[PED_ME_MAX_ACTORS];
    /* Private worker scratch starts on a separate cache line. After the
       first submission only active descriptors/results cross the CPU cache. */
    float mats[PED_ME_MAX_BONES][16] __attribute__((aligned(64)));
    PedNativePoint world[PED_NATIVE_MAX_POSITIONS];
} __attribute__((aligned(64))) PedMeJob;
static inline unsigned ped_render_job_header_bytes(unsigned count)
{return (unsigned)(offsetof(PedMeJob,entry)+count*sizeof(PedMeEntry)+63u)&~63u;}
int ped_render_step(PedMeJob *);
#endif
