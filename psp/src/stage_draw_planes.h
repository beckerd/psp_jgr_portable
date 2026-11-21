#ifndef JGR_STAGE_DRAW_PLANES_H
#define JGR_STAGE_DRAW_PLANES_H
/* Current-camera planes are packed once for world-space batch clipping.
   The city-plan budget includes both tables. Local prop planes and isolated
   draws use the caller's scratch. */
static ClipMathPlanes city_screen_packed,city_guard_packed;
static unsigned city_planes_ready;
static const ClipMathPlanes *stage_draw_planes(const float planes[6][4],ClipMathPlanes *local)
{
    if(city_planes_ready) {
        if(planes==stage_prepared.planes)return &city_screen_packed;
        if(planes==stage_prepared.guard)return &city_guard_packed;
    }
    clip_math_prepare(local,planes);return local;
}
#endif
