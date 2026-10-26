#ifndef JGR_TRAFFIC_DRAW_PROFILE_H
#define JGR_TRAFFIC_DRAW_PROFILE_H
#include "diagnostics.h"

#define TRAFFIC_DRAW_DISTANCE 700.f
typedef struct {
    unsigned frames,candidates,source_rejected,frustum_rejected,close_kept;
    unsigned drawn,near_drawn,far_drawn,posed_bones,triangles,us,sample_prepares;
    unsigned bounds_prepares,state_batches,distance_rejected;
} TrafficDrawProfile;
void traffic_draw_profile(TrafficDrawProfile *); /* read and reset */
void traffic_draw_totals(TrafficDrawProfile *); /* current interval; does not reset */

typedef struct {unsigned mode,calls,skipped,world_tick,active,submitted_calls;} TrafficDrawProbe;
#if JGR_TRAFFIC_TEST
void traffic_draw_probe_select(unsigned mode);
void traffic_draw_probe_reset(void);
void traffic_draw_probe_snapshot(TrafficDrawProbe *);
#else
#define traffic_draw_probe_select(mode) ((void)0)
#define traffic_draw_probe_reset() ((void)0)
#endif

#endif
