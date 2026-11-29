#ifndef JGR_SHADOW_CADENCE_H
#define JGR_SHADOW_CADENCE_H

/* Frames since the source pose was captured. A refresh becoming due does
   not cancel the single in-flight job or retire the last drawable pose. */
#define SHADOW_ACTOR_REFRESH_FRAMES 1u
#define SHADOW_GARAGE_REFRESH_FRAMES 2u
#define SHADOW_CITY_REFRESH_FRAMES 3u
#define SHADOW_RECEIVER_REFRESH_FRAMES 5u
#define SHADOW_JOB_TIMEOUT_FRAMES 10u
#define SHADOW_MAX_AGE 20u

#endif
