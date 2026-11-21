#ifndef JGR_SHADOW_WALL_SECTIONS_H
#define JGR_SHADOW_WALL_SECTIONS_H

#include "stage.h"
#include "level_shadow.h"

typedef struct { unsigned short object,batch,face; } ShadowWallFace;
typedef struct { unsigned short placement; short winding; } ShadowWallTerm;
typedef struct {
    ShadowWallFace source;
    unsigned first_vertex,vertex_count,first_term,term_count;
} ShadowWallCell;
typedef struct {
    ShadowWallCell *cells;
    float (*vertices)[3];
    ShadowWallTerm *terms;
    unsigned cell_count,vertex_count,term_count;
} ShadowWallSections;

/* The input faces identify triangles of the resident authored world or its far
   mesh. Each cell is a convex triangle fan carrying per-placement winding.
   When several junctions subdivide its sides, the fan may start at an interior
   vertex and repeat the first boundary vertex to close its ring. */
int shadow_wall_sections_build(ShadowWallSections *,const Stage *,const LevelShadow *,
                               const ShadowWallFace *,unsigned face_count);
#define SHADOW_WALL_GUARD_WIDTH 1.0f

/* For stencil rendering gated by the exact original depth-tested triangle:
   partial shadow regions extend beyond the outer raster edge of the receiver. */
int shadow_wall_sections_build_guarded(ShadowWallSections *,const Stage *,const LevelShadow *,
                                       const ShadowWallFace *,unsigned face_count);
void shadow_wall_sections_free(ShadowWallSections *);

#endif
