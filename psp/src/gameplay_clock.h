#ifndef JGR_GAMEPLAY_CLOCK_H
#define JGR_GAMEPLAY_CLOCK_H

typedef struct {
    unsigned last_swap;
    int valid;
} GameplayClock;

/* Sample once per game loop. A completed, paced swap has a stable VBlank
   number even when the CPU takes different amounts of time to build each
   draw list. Two refreshes advance one original 30 Hz gameplay tick. */
static inline float gameplay_clock_step(GameplayClock *clock, unsigned swap,
                                        int paced, float wall_dt)
{
    unsigned refreshes = swap - clock->last_swap;
    int previous_valid = clock->valid;
    clock->last_swap = swap;
    clock->valid = paced && (!previous_valid || refreshes != 0);
    if (!clock->valid) return wall_dt;
    /* On entry the wall sample can include loading the stage or releasing
       pause assets. The next swap will already account for a missed refresh. */
    if (!previous_valid) return wall_dt < 1.f / 30.f ? wall_dt : 1.f / 30.f;
    return refreshes >= 6 ? 0.1f : refreshes * (1.f / 60.f);
}

/* Read the last completed swap without waiting for the GE. */
float gfx_gameplay_elapsed(GameplayClock *clock, int live, float wall_dt);

#endif
