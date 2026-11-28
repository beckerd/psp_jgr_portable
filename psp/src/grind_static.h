#ifndef JGR_GRIND_STATIC_H
#define JGR_GRIND_STATIC_H
#include "charpose.h"
#include "char_material_bounds.h"
/* Computer-prepared world geometry. File records contain offsets, never
   pointers; textures and the original animated channels stay in the JGC. */
typedef struct GrindStatic GrindStatic;
GrindStatic *grind_static_load(Chars *,const char *,unsigned);
struct GrindProps;
unsigned grind_props_static_bytes(const struct GrindProps *);
void grind_signs_mark_depth(Chars *,GrindStatic *,unsigned binding);
unsigned grind_static_bytes(const GrindStatic *);
void grind_props_early_prefetch(struct GrindProps *,const float [3],const float [6][4]);
unsigned grind_static_work(const GrindStatic *,unsigned,unsigned,const float [6][4]);
void grind_static_prefetch(GrindStatic *,Chars *,unsigned,unsigned,const float *,unsigned,const CharLight *);
void grind_static_me_totals(unsigned [8]);
void grind_static_poll(const Chars *);
void grind_static_retire(GrindStatic *,const Chars *,unsigned);
typedef struct {unsigned hierarchy;CharBindBound box;} GrindLiftBounds;
int grind_lift_pose_visible(Chars *,unsigned,const float *,const CharPose *,unsigned,CharMaterialInstance *,
                            const CharMaterialBounds *,GrindLiftBounds *);
void grind_lift_draw_cached(Chars *,unsigned,const float *,const CharPose *,unsigned,CharMaterialInstance *,const CharLight *,int,const float [6][4]);
void grind_static_free(GrindStatic *);
void grind_static_scope(GrindStatic *,int);
void grind_static_guard(const float [6][4]);
unsigned chars_merge_material_ordered_nodes(Chars *,const unsigned char *keep_nodes);
void chars_draw_material_bind_meshes_clipped(Chars *,int,const float *,int,const float [6][4],unsigned hidden_meshes);
int grind_static_draw(GrindStatic *,Chars *,unsigned,unsigned,const float *,unsigned,int,const float [6][4]);
unsigned grind_static_source_hash(const Chars *,unsigned);
unsigned grind_static_hash(unsigned,const void *,unsigned);
#endif
