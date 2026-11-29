#ifndef JGR_GRIND_TOUR_H
#define JGR_GRIND_TOUR_H
#if JGR_GRIND_TOUR
#include "grind_tour_filter.h"
#if JGR_GRIND_TEXTURE_TOUR
#define GRIND_TOUR_BYTES 36864u
#else
#define GRIND_TOUR_BYTES 24576u
#endif
typedef struct {
    const char *name, *camera_source;
    int zone;
    float position[3], eye[3], forward_x, forward_z;
} GrindTourView;
typedef struct {
    unsigned frame, elapsed, ge_wait, display_wait, retire, refreshes;
    unsigned cpu, player, gangs, floor, floor_samples, city_prep, city_draw, props, actors;
    unsigned city_tri, far_tri, sign_tri;
} GrindTourSample;
const GrindTourView *grind_tour_view(void);
void grind_tour_start(const float position[3], int zone);
void grind_tour_advance(void);
void grind_tour_submit(unsigned frame);
void grind_tour_sample(const GrindTourSample *s);
void grind_tour_stop(const char *reason);
int grind_tour_needs_save(void);
int grind_tour_retry(void);
void grind_tour_save(const float position[3],int zone,int restored);
const char *grind_tour_hud(void);
#else
#define GRIND_TOUR_BYTES 0u
#endif
#endif
