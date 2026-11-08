#ifndef JGR_SAVINGS_PROBE_H
#define JGR_SAVINGS_PROBE_H
#include "diagnostics.h"
/* Diagnostic-only rendering policies. Simulation and ME ownership never change. */
enum {
    SAVINGS_NORMAL, SAVINGS_CITY1000, SAVINGS_CITY800, SAVINGS_CITY600,
    SAVINGS_LOD75, SAVINGS_LOD50, SAVINGS_COMBINED,
    SAVINGS_NO_BUILDINGS, SAVINGS_NO_SCENERY, SAVINGS_NO_HOUSES,
    SAVINGS_NO_PEDS, SAVINGS_NO_PICKUPS, SAVINGS_NO_ARROWS,
    SAVINGS_NO_EFFECTS, SAVINGS_NO_CITY_DRAW, SAVINGS_NO_ACTORS, SAVINGS_NO_TAGS, SAVINGS_MODES
};
#define SAVINGS_PROBE_BYTES (JGR_SAVINGS_PROBE ? 49152u:0u)
#define SAVINGS_WARMUP 12u
#define SAVINGS_SAMPLES 24u
#define SAVINGS_BLOCKS (4u*(SAVINGS_MODES-1u)+1u)
#if JGR_SAVINGS_PROBE
#include "fps_profile.h"
unsigned savings_probe_mode(void);
int savings_probe_active(void);
int savings_probe_ready(void);
int savings_probe_owns_frame(unsigned frame);
void savings_probe_button(void);
void savings_probe_cancel(unsigned reason);
void savings_probe_scene(unsigned frame,unsigned stage,int eligible,const float clip[16]);
void savings_probe_sample(const FpsProfileTotal *,const FpsProfileScene *);
int savings_probe_save(void);
void savings_probe_status(char *,unsigned);
#else
static inline unsigned savings_probe_mode(void){return SAVINGS_NORMAL;}
static inline int savings_probe_active(void){return 0;}
#endif
static inline int savings_probe_hide(unsigned mode){return savings_probe_mode()==mode;}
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
static inline int savings_probe_city_record(unsigned kind)
{
    unsigned mode=savings_probe_mode();
    return !((mode==SAVINGS_NO_BUILDINGS && kind==2) ||
        (mode==SAVINGS_NO_SCENERY && (kind==1 || kind>=9)));
}
#endif
