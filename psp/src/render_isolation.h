#ifndef JGR_RENDER_ISOLATION_H
#define JGR_RENDER_ISOLATION_H
#include "diagnostics.h"
/* Raster modes retain geometry. The optional city submission comparison
   also bypasses city material/geometry submission, retaining preparation. */
enum { ISO_CITY=1,ISO_PEDS=2,ISO_PROPS=4,ISO_EFFECTS=8,ISO_OTHER=16,ISO_ALL=31,ISO_CITY_BYPASS=32,
       ISO_CITY_CLIP_TIMING=64,ISO_CITY_SUBMIT_TIMING=128,ISO_CITY_TEXTURE=256,
       ISO_PICKUPS=512,ISO_PLAYER_FX=1024,ISO_PAINT_FX=2048,ISO_WORLD_TAGS=4096,
       ISO_ARROWS=8192,ISO_ACTOR_TAGS=16384,ISO_CITY_NATIVE=32768,ISO_RIVAL_COMMANDS=65536,ISO_TRAFFIC_BYPASS=131072 };
#define ISO_GPU_RASTER (ISO_ALL|ISO_PICKUPS|ISO_PLAYER_FX|ISO_PAINT_FX|ISO_WORLD_TAGS|ISO_ARROWS|ISO_ACTOR_TAGS)
#define ISO_TARGETS ((JGR_RIVAL_TEST || JGR_TRAFFIC_TEST) ? 1u:JGR_GPU_FOCUS ? 14u:JGR_CITY_SUBMISSION ? 2u:5u)
#define ISO_WINDOWS_PER_ROUND (ISO_TARGETS*2u+1u)
#define ISO_WINDOWS (JGR_CITY_HUNT ? 96u:ISO_WINDOWS_PER_ROUND*2u)
#define ISO_SETTLE (JGR_CITY_HUNT ? 4u:JGR_GPU_FOCUS ? 6u:(JGR_CITY_SUBMISSION || JGR_TRAFFIC_TEST) ? 8u:6u)
#define ISO_SAMPLES (JGR_CITY_HUNT ? 8u:JGR_GPU_FOCUS ? 24u:(JGR_CITY_SUBMISSION || JGR_TRAFFIC_TEST) ? 32u:16u)
#define ISO_BUDGET_BYTES ((JGR_RIVAL_TEST ? 80u:JGR_GPU_FOCUS ? 160u:JGR_CITY_HUNT ? 128u:JGR_CITY_HYPOTHESES ? 64u:48u)*1024u)
typedef struct {unsigned requested,active,window,frame,generation,completed,cancelled;} RenderIsolation;
static inline unsigned isolation_mask(unsigned window)
{
#if JGR_TRAFFIC_TEST
    static const unsigned masks[ISO_TARGETS]={ISO_TRAFFIC_BYPASS};
#elif JGR_RIVAL_TEST
    static const unsigned masks[ISO_TARGETS]={ISO_RIVAL_COMMANDS};
#elif JGR_GPU_FOCUS
    static const unsigned masks[ISO_TARGETS]={ISO_CITY_NATIVE,ISO_CITY_TEXTURE,ISO_CITY,ISO_PROPS,ISO_PEDS,ISO_OTHER,ISO_EFFECTS,ISO_PICKUPS,
        ISO_PLAYER_FX,ISO_PAINT_FX,ISO_WORLD_TAGS,ISO_ARROWS,ISO_ACTOR_TAGS,ISO_ALL};
#elif JGR_CITY_HYPOTHESES
    static const unsigned masks[ISO_TARGETS]={ISO_CITY_CLIP_TIMING,ISO_CITY_SUBMIT_TIMING};
#elif JGR_CITY_SUBMISSION
    static const unsigned masks[ISO_TARGETS]={ISO_CITY,ISO_CITY_BYPASS};
#else
    static const unsigned masks[ISO_TARGETS]={ISO_CITY,ISO_PEDS,ISO_PROPS,ISO_EFFECTS,ISO_ALL};
#endif
    unsigned at=window%ISO_WINDOWS_PER_ROUND;
    if(!(at&1))return 0;
    unsigned target=(at-1)/2;
    return masks[window>=ISO_WINDOWS_PER_ROUND ? ISO_TARGETS-1-target:target];
}
static inline const char *isolation_name(unsigned mask)
{
    switch(mask) {
    case ISO_TRAFFIC_BYPASS:return "TRAFFIC_RENDER_OFF";
    case ISO_RIVAL_COMMANDS:return "RIVAL_COMMANDS_OFF";
    case ISO_CITY:return "CITY";case ISO_CITY_BYPASS:return "CITY_SUBMISSION_BYPASS";
    case ISO_CITY_CLIP_TIMING:return "CLIP_TIMING";case ISO_CITY_SUBMIT_TIMING:return "MATERIAL_SUBMIT_TIMING";
    case ISO_PEDS:return "PEDESTRIANS";
    case ISO_PROPS:return "PROPS_VEHICLES";case ISO_EFFECTS:return "EFFECTS";
    case ISO_OTHER:return "SKY_OTHER_ACTORS";
    case ISO_ALL:return "ALL_WORLD";default:return "BASELINE";
    case ISO_CITY_TEXTURE:return "CITY_OPAQUE_TEXTURE_OFF";
    case ISO_CITY_NATIVE:return "NORMAL_WITHOUT_ADAPTER";
    case ISO_PICKUPS:return "PICKUPS";case ISO_PLAYER_FX:return "PLAYER_SKATE_FIRE_SPLASH";
    case ISO_PAINT_FX:return "SPRAY_MIST_BUBBLE";case ISO_WORLD_TAGS:return "WORLD_GRAFFITI";
    case ISO_ARROWS:return "FLOATING_ARROWS";case ISO_ACTOR_TAGS:return "ACTOR_TAGS_COUNTERS";
    }
}
static inline int isolation_measuring(const RenderIsolation *s)
{return s->active && s->frame>=ISO_SETTLE;}
/* Called only for completed, matched submitted frames. Return 1 after the
   final window. Window changes occur after retirement, before the next draw. */
static inline int isolation_advance(RenderIsolation *s)
{
    if(!s->active)return 0;
    if(++s->frame<ISO_SETTLE+ISO_SAMPLES)return 0;
    s->frame=0;
    if(++s->window<ISO_WINDOWS)return 0;
    s->active=0;s->completed=1;return 1;
}
static inline void isolation_request(RenderIsolation *s)
{if(!s->active)s->requested=1;}
static inline void isolation_start(RenderIsolation *s,unsigned generation)
{*s=(RenderIsolation){.active=1,.generation=generation};}
static inline void isolation_cancel(RenderIsolation *s)
{s->requested=s->active=0;s->cancelled=1;}
#endif
