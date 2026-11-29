#ifndef JGR_GRIND_RENDER_H
#define JGR_GRIND_RENDER_H

#include "char_material_bounds.h"
#include "diagnostics.h"

#if JGR_FPS_LOGGING || JGR_DIAGNOSTICS || JGR_TEST_GRIND_ME
#define GRIND_RENDER_PROFILING 1
#else
#define GRIND_RENDER_PROFILING 0
#endif

enum {GRIND_SIGNS_ON_ME=1,GRIND_LIFTS_ON_ME=2,GRIND_LIGHTS_ON_ME=4};
typedef struct GrindAdMips GrindAdMips;
GrindAdMips *grind_ad_mips_create(const Chars *,unsigned binding);
void grind_ad_mips_free(GrindAdMips *);
void chars_grind_mip_scope(int enabled,const GrindAdMips *);
/* Begin once per rendered view, including held views. The returned targets
   accept fresh work. Each draw consumes a completed packet in its original
   pass and order. Cold placements appear when their first packet is ready. */
int chars_grind_me_open(unsigned budget);
unsigned chars_grind_me_begin(const float view[16],const float planes[6][4],const float guard[6][4],
                              const CharLight *normal,const CharLight *cel,unsigned targets,unsigned every_frame,
                              const float clip[16]);
void chars_grind_me_add(unsigned placement,const Chars *bank,unsigned model,const float root[16],
                        int motion,unsigned frame,const struct CharPose *pose,unsigned hidden_meshes,
                        const CharMaterialBounds *bounds,int use_guard,const void *cached_instance);
void chars_grind_me_kick(unsigned target);
int chars_grind_me_draw(unsigned placement,Chars *bank,unsigned model,unsigned pass,unsigned lift_frame);
void chars_grind_me_forget_placement(unsigned placement);
void chars_grind_me_cancel(void);
void chars_grind_me_close(void);
#if GRIND_RENDER_PROFILING
void chars_grind_me_cpu_draw(unsigned family);
enum {GRIND_RENDER_MEMORY,GRIND_RENDER_QUEUED,GRIND_RENDER_READY,GRIND_RENDER_LATE_PASSES,GRIND_RENDER_FAILED,
      GRIND_RENDER_USED_SIGNS,GRIND_RENDER_USED_LIFTS,GRIND_RENDER_CPU_SIGNS,GRIND_RENDER_CPU_LIFTS,
      GRIND_RENDER_CHUNKS,GRIND_RENDER_TICKS,GRIND_RENDER_DECLINED,GRIND_RENDER_REUSE_HITS,
      GRIND_RENDER_REUSE_VERTICES,GRIND_RENDER_USED_LIGHTS,GRIND_RENDER_CPU_LIGHTS,
      GRIND_RENDER_HELD_SIGNS,GRIND_RENDER_HELD_LIFTS,GRIND_RENDER_HELD_LIGHTS,
      GRIND_RENDER_COLD_SIGNS,GRIND_RENDER_COLD_LIFTS,GRIND_RENDER_COLD_LIGHT_VIEWS,
      GRIND_RENDER_QUEUED_SIGNS,GRIND_RENDER_QUEUED_LIFTS,GRIND_RENDER_QUEUED_LIGHTS,
      GRIND_RENDER_COMPARABLE_LIFT_DRAWS,GRIND_RENDER_REPEATED_LIFT_DRAWS,GRIND_RENDER_MAX_TICKS,GRIND_RENDER_COUNTERS};
void chars_grind_me_profile(unsigned out[GRIND_RENDER_COUNTERS]);
#else
#define chars_grind_me_cpu_draw(family) ((void)0)
#endif

#endif
