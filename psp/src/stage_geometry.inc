/* Read the existing submission count at draw boundaries. No extra mesh
   walk, clock reads, allocation or GE work. Retained lists store this count
   alongside their existing triangle total. Later shared-bank props are
   outside this city scope. */
#include "fps_profile.h"
#if JGR_FPS_LOGGING
static unsigned stage_geometry_far;
typedef struct {const Stage *stage;unsigned before,far;} StageGeometryScope;
static void stage_geometry_close(const StageGeometryScope *scope)
{if(scope->far)stage_geometry_far+=(unsigned)scope->stage->drawn_tris-scope->before;}
#define STAGE_GEOMETRY_SCOPE(s,is_far) StageGeometryScope geometry_scope \
    __attribute__((cleanup(stage_geometry_close)))={(s),(unsigned)(s)->drawn_tris,!!(is_far)}
static void stage_geometry_report(const Stage *s)
{
#ifdef JGR_STAGE_GROUPING
    /* The optional experimental grouping scan defers batches across object
       boundaries. Report its exact total without inventing an LOD split. */
    fps_profile_geometry(FPS_GEOMETRY_CITY_UNCLASSIFIED,(unsigned)s->drawn_tris);
#else
    fps_profile_geometry(FPS_GEOMETRY_CITY_NEAR,(unsigned)s->drawn_tris-stage_geometry_far);
    fps_profile_geometry(FPS_GEOMETRY_CITY_FAR,stage_geometry_far);
#endif
}
#else
#define STAGE_GEOMETRY_SCOPE(s,is_far) ((void)0)
#endif
