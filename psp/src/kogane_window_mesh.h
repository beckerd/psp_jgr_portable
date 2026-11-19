#ifndef JGR_KOGANE_WINDOW_MESH_H
#define JGR_KOGANE_WINDOW_MESH_H
#include "charanim.h"
unsigned chars_merge_material_pair(Chars *c,unsigned pair);
/* Optional exact, world-space bind geometry for a fixed placement and light.
   The bank owns the indices and materials. Free with the placement after its GE fence. */
typedef struct CharBindGeometry CharBindGeometry;
CharBindGeometry *chars_bind_geometry_create(Chars *,unsigned model,const float root[16],const CharLight *);
int chars_bind_geometry_matches(const CharBindGeometry *,const CharLight *);
void chars_bind_geometry_scope(const CharBindGeometry *);
#endif
