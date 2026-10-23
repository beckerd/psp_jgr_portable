#ifndef JGR_TRAFFIC_DRAW_PROFILE_H
#define JGR_TRAFFIC_DRAW_PROFILE_H

#define TRAFFIC_DRAW_DISTANCE 700.f
typedef struct {
    unsigned frames,candidates,source_rejected,frustum_rejected,close_kept;
    unsigned drawn,near_drawn,far_drawn,posed_bones,triangles,us,sample_prepares;
    unsigned bounds_prepares,state_batches,distance_rejected;
} TrafficDrawProfile;
void traffic_draw_profile(TrafficDrawProfile *); /* read and reset */
void traffic_draw_totals(TrafficDrawProfile *); /* current interval; does not reset */

#endif
