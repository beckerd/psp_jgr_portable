#ifndef JGR_SAVINGS_PROBE_H
#define JGR_SAVINGS_PROBE_H
#include "diagnostics.h"
#ifndef JGR_GRIND_FOCUS
#define JGR_GRIND_FOCUS 0
#endif
#ifndef JGR_GRIND_HOTSPOTS
#define JGR_GRIND_HOTSPOTS 0
#endif
#ifndef JGR_GRIND_LOD_TRIALS
#define JGR_GRIND_LOD_TRIALS 0
#endif
#ifndef JGR_GRIND_VIEW_TRIALS
#define JGR_GRIND_VIEW_TRIALS 0
#endif
#ifndef JGR_GRIND_ME_TRIALS
#define JGR_GRIND_ME_TRIALS 0
#endif
#ifndef JGR_GRIND_ME_CADENCE_TRIALS
#define JGR_GRIND_ME_CADENCE_TRIALS 0
#endif
#if JGR_GRIND_ME_CADENCE_TRIALS && !JGR_GRIND_ME_TRIALS
#error "GRIND_ME_CADENCE_TRIALS requires GRIND_ME_TRIALS"
#endif
#if JGR_GRIND_ME_TRIALS && !JGR_GRIND_VIEW_TRIALS
#error "GRIND_ME_TRIALS requires GRIND_VIEW_TRIALS"
#endif
#if JGR_GRIND_VIEW_TRIALS && !JGR_GRIND_LOD_TRIALS
#error "GRIND_VIEW_TRIALS requires GRIND_LOD_TRIALS"
#endif
#if JGR_GRIND_HOTSPOTS && (!JGR_GRIND_FOCUS || !JGR_GRIND_PROBE)
#error "GRIND_HOTSPOTS requires GRIND_FOCUS and GRIND_PROBE"
#endif
#if JGR_GRIND_LOD_TRIALS && (!JGR_GRIND_FOCUS || !JGR_GRIND_PROBE || JGR_GRIND_HOTSPOTS)
#error "GRIND_LOD_TRIALS requires GRIND_FOCUS and GRIND_PROBE, excluding GRIND_HOTSPOTS"
#endif
/* Diagnostic-only rendering policies. Simulation and ME ownership never change. */
enum {
    SAVINGS_NORMAL, SAVINGS_CITY1000, SAVINGS_CITY800, SAVINGS_CITY600,
    SAVINGS_LOD75, SAVINGS_LOD50, SAVINGS_COMBINED,
    SAVINGS_NO_BUILDINGS, SAVINGS_NO_SCENERY, SAVINGS_NO_HOUSES,
    SAVINGS_NO_PEDS, SAVINGS_NO_PICKUPS, SAVINGS_NO_ARROWS,
    SAVINGS_NO_EFFECTS, SAVINGS_NO_CITY_DRAW, SAVINGS_NO_ACTORS, SAVINGS_NO_TAGS,
    SAVINGS_NO_GRIND_SIGNS, SAVINGS_HOLD_GRIND_SIGNS, SAVINGS_NO_GRIND_LIFTS,
    SAVINGS_NO_GRIND_LIGHTS, SAVINGS_NO_TRAFFIC, SAVINGS_NO_SHADOWS, SAVINGS_NO_SKY,
    SAVINGS_WORLD75,SAVINGS_WORLD50,SAVINGS_CITY_FLAT,SAVINGS_CITY_NO_NEAR,SAVINGS_CITY_NO_FAR,
    SAVINGS_CITY_NO_OPAQUE,SAVINGS_CITY_NO_ALPHA,SAVINGS_NO_CITY_SIGNS,SAVINGS_SIGN_CPU,
    SAVINGS_HOLD_LIFTS,SAVINGS_CITY_UNBATCHED,
    SAVINGS_SIGN24,SAVINGS_SIGN27,SAVINGS_SIGN23,SAVINGS_SIGN16,SAVINGS_SIGN20,SAVINGS_SIGN21,
    SAVINGS_FAR_BACKING,SAVINGS_FAR_WINDOW34,SAVINGS_FAR_WINDOW25,SAVINGS_FAR_WALL70,
    SAVINGS_FAR_DOOR90,SAVINGS_FAR_SHOPS64,
    SAVINGS_SIGN_LOD50,SAVINGS_CITY_LOD50,SAVINGS_SIGN_CITY_LOD50,SAVINGS_CITY_MIP_BIAS,
    SAVINGS_GRIND_LATE_SKY,SAVINGS_FREEZE_GRIND_SIGNS,SAVINGS_NO_OCCLUDED_SIGN_GROUP,
    SAVINGS_GRIND_ME_CPU,SAVINGS_GRIND_ME_SIGNS_ONLY,SAVINGS_GRIND_ME_LIFTS_ONLY,SAVINGS_GRIND_ME_LIGHTS_ONLY,
    SAVINGS_GRIND_ME_EVERY_FRAME,SAVINGS_MODES
};
#define SAVINGS_VIEW_CANDIDATES (JGR_GRIND_ME_CADENCE_TRIALS ? 1u:JGR_GRIND_ME_TRIALS ? 4u:9u)
#define SAVINGS_TEST_MODES (JGR_GRIND_VIEW_TRIALS ? 1u+SAVINGS_VIEW_CANDIDATES:JGR_GRIND_LOD_TRIALS ? 7u:JGR_GRIND_PROBE ? 15u:17u)
#define SAVINGS_PROBE_BYTES (JGR_SAVINGS_PROBE ? 49152u:0u)
#define SAVINGS_WARMUP 12u
#define SAVINGS_SAMPLES 24u
#define SAVINGS_BLOCKS (4u*(SAVINGS_TEST_MODES-1u)+1u)
#if JGR_SAVINGS_PROBE
#include "fps_profile.h"
unsigned savings_probe_mode(void);
float savings_probe_fps(void);
int savings_probe_active(void);
int savings_probe_ready(void);
int savings_probe_owns_frame(unsigned frame);
void savings_probe_button(void);
void savings_probe_cancel(unsigned reason);
void savings_probe_scene(unsigned frame,unsigned stage,int eligible,const float clip[16]);
void savings_probe_sample(const FpsProfileTotal *,const FpsProfileScene *);
int savings_probe_save(void);
void savings_probe_status(char *,unsigned);
#if JGR_GRIND_VIEW_TRIALS
unsigned savings_probe_camera_frame(void);
int savings_probe_view_result(unsigned index,float *normal_fps,float *trial_fps,const char **label);
#endif
/* Successful short-trial capture only: a candidate and its local normal
   brackets, aggregated across both repeats. No significance claim. */
int savings_probe_lod_result(unsigned mode,float *normal_fps,float *trial_fps);
#else
static inline unsigned savings_probe_mode(void){return SAVINGS_NORMAL;}
static inline int savings_probe_active(void){return 0;}
static inline int savings_probe_owns_frame(unsigned frame){(void)frame;return 0;}
static inline int savings_probe_lod_result(unsigned m,float *n,float *t){(void)m;(void)n;(void)t;return 0;}
#endif
static inline int savings_probe_grind_me_every_frame(void)
{
#if JGR_GRIND_ME_CADENCE_TRIALS
    return savings_probe_mode()==SAVINGS_GRIND_ME_EVERY_FRAME;
#elif JGR_GRIND_ME_TRIALS
    return 1u; /* Preserve the original hardware renderer comparison. */
#else
    return 0;
#endif
}
static inline int savings_probe_hide(unsigned mode)
{unsigned active=savings_probe_mode();return active==mode || (active==SAVINGS_NO_CITY_SIGNS && (mode==SAVINGS_NO_CITY_DRAW || mode==SAVINGS_NO_GRIND_SIGNS));}
static inline unsigned savings_probe_world_quarters(void)
{unsigned m=savings_probe_mode();return m==SAVINGS_WORLD75?3:m==SAVINGS_WORLD50?2:4;}
static inline int savings_probe_city_draw(int far,int pass)
{unsigned m=savings_probe_mode();return !(m==SAVINGS_CITY_NO_NEAR && !far) && !(m==SAVINGS_CITY_NO_FAR && far) &&
    !(m==SAVINGS_CITY_NO_OPAQUE && !pass) && !(m==SAVINGS_CITY_NO_ALPHA && pass);}
/* Narrow removal trials selected from the captured Grind view. These
   identify candidates, not acceptable final visuals or additive savings. */
static inline int savings_probe_sign_draw(unsigned type)
{
#if JGR_GRIND_HOTSPOTS
    unsigned m=savings_probe_mode();
    static const unsigned types[]={24,27,23,16,20,21};
    if(m>=SAVINGS_SIGN24 && m<=SAVINGS_SIGN21)return type!=types[m-SAVINGS_SIGN24];
#else
    (void)type;
#endif
    return 1;
}
static inline int savings_probe_far_texture(int far,int texture)
{
#if JGR_GRIND_HOTSPOTS
    if(!far)return 1;
    switch(savings_probe_mode()) {
    case SAVINGS_FAR_BACKING:return texture<130 || texture>132;
    case SAVINGS_FAR_WINDOW34:return texture!=34;
    case SAVINGS_FAR_WINDOW25:return texture!=25;
    case SAVINGS_FAR_WALL70:return texture!=70;
    case SAVINGS_FAR_DOOR90:return texture!=90;
    case SAVINGS_FAR_SHOPS64:return texture!=64;
    }
#else
    (void)far;(void)texture;
#endif
    return 1;
}
static inline float savings_probe_city_distance(float normal)
{
    switch(savings_probe_mode()) {
    case SAVINGS_CITY1000:return 1000.f;
    case SAVINGS_CITY800:case SAVINGS_COMBINED:return 800.f;
    case SAVINGS_CITY600:return 600.f;
    default:return normal;
    }
}
/* Scale squared thresholds only where an authored near/far pair exists. */
static inline float savings_probe_lod2(float normal)
{
    unsigned mode=savings_probe_mode();
    return normal*(mode==SAVINGS_LOD75 ? .5625f:
        mode==SAVINGS_LOD50 || mode==SAVINGS_COMBINED ? .25f:1.f);
}
/* The short Grind trial never changes the generic placed-scenery policy.
   Call these only for records with a renderable authored far alternative. */
static inline float savings_probe_sign_lod2(float normal)
{
#if JGR_GRIND_LOD_TRIALS
    unsigned mode=savings_probe_mode();
    if(mode==SAVINGS_SIGN_LOD50 || mode==SAVINGS_SIGN_CITY_LOD50)return normal*.25f;
#endif
    return normal;
}
static inline float savings_probe_city_lod2(float normal)
{
#if JGR_GRIND_LOD_TRIALS
    unsigned mode=savings_probe_mode();
    if(mode==SAVINGS_CITY_LOD50 || mode==SAVINGS_SIGN_CITY_LOD50)return normal*.25f;
#endif
    return savings_probe_lod2(normal);
}
static inline float savings_probe_city_mip_bias(float normal)
{
#if JGR_GRIND_LOD_TRIALS
    if(savings_probe_mode()==SAVINGS_CITY_MIP_BIAS)return normal+1.f;
#endif
    return normal;
}
static inline int savings_probe_city_record(unsigned kind)
{
    unsigned mode=savings_probe_mode();
    return !((mode==SAVINGS_NO_BUILDINGS && kind==2) ||
        (mode==SAVINGS_NO_SCENERY && (kind==1 || kind>=9)));
}
#endif
