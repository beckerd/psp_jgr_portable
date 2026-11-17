#ifndef JGR_CHAR_MATERIAL_BOUNDS_H
#define JGR_CHAR_MATERIAL_BOUNDS_H
#include "charanim.h"
/* Owner-local boxes for rigid-owner material geometry. Optional, allocated
   once by the owner and scoped only around synchronous rendering. */
typedef struct {float center[3],extent[3];} CharMaterialBounds;
CharMaterialBounds *chars_material_bounds_create(const Chars *c);
void chars_material_bounds_scope(const Chars *c,const CharMaterialBounds *bounds);
#endif
