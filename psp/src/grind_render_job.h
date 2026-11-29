#ifndef JGR_GRIND_RENDER_JOB_H
#define JGR_GRIND_RENDER_JOB_H
#include "char_material_bounds.h"
#include "prop_render_job.h"

enum { GRIND_RENDER_ENTRIES=33, GRIND_RENDER_BONES=64, GRIND_RENDER_CLIP_CODES=512 };

typedef struct {
    const Chars *bank;
    const CharMaterialBounds *bounds;
    float root[16],frame;
    int model,motion;
    unsigned placement,hidden_meshes,has_pose,use_guard,cached_passes;
    const CharPose *pose;
    unsigned first_draw,num_draws,first_matrix,ready;
} GrindRenderEntry;

typedef struct {
    unsigned batch,first_vertex,count,ge_skin,clipped;
    const unsigned short *indices;
} GrindRenderBatch;

struct GrindPieceCache;
typedef struct {
    float planes[6][4],guard[6][4],view[16],retained_clip[16];
    unsigned has_planes,has_guard,ge_precision,widen_sides;
    CharLight normal,cel;
    GrindRenderEntry entries[GRIND_RENDER_ENTRIES];
    CharPose lift_poses[2][6];
    unsigned count;
    PropMeVertex *vertices;
    unsigned vertex_capacity,vertex_count;
    GrindRenderBatch *draws;
    unsigned draw_capacity,draw_count;
    float (*matrices)[16];
    unsigned matrix_capacity,matrix_count;
    struct GrindPieceCache *cache;
    /* Written by a single worker, reset at offer. Raw indexed vertices grow
       from the front; clipping temporarily borrows the far end of the arena. */
    unsigned next,phase,bone,part,batch,vertex,index,first_vertex,raw,mask;
    unsigned stream_start,light_mode,posed_bounds,actor_outside,cached,all,classified;
    unsigned owner_bits[2],classify_owners,ge_candidate,ge_used,ge_units;
    unsigned char ge_slots[GRIND_RENDER_BONES];
    float low[3],high[3],batch_low[3],batch_high[3];
    unsigned char cross[GRIND_RENDER_BONES],outside[GRIND_RENDER_BONES],valid[GRIND_RENDER_BONES/8];
    unsigned char clip_codes[GRIND_RENDER_CLIP_CODES];
    float direction[3],local[GRIND_RENDER_BONES][3];
    SourceNormalPalette normal_palette;
    CharSampleCursor cursor;
    int cache_owner;
} GrindRenderJob;

/* Returns one only when every entry is complete or has requested fallback. */
int grind_render_step(GrindRenderJob *job);
#endif
