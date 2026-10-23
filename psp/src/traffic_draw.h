#ifndef JGR_TRAFFIC_DRAW_H
#define JGR_TRAFFIC_DRAW_H
#include "charanim.h"
#include "object_view.h"
#include "pathworld.h"
#include "traffic_draw_profile.h"

/* 06b920 uses circle 0c3498 (stage_render_medium_circle, slot 0) and the
   0c3344 wedge whose apex sits tag_back behind the eye. The stage owns the
   circle's live range, including Kogane's sticky sector overrides. Set
   objects (091f64) share this view. */
static inline void traffic_view_setup(ObjectView *v,const ObjectView *objects,float ahead,float radius)
{
    *v=*objects;
    if(!isfinite(ahead) || !isfinite(radius) || radius<=0.f){v->valid=0;return;}
    v->cx=v->eye[0]+v->fx*ahead;v->cz=v->eye[2]+v->fz*ahead;
    v->radius2=radius*radius;
}
static inline int traffic_view_visible(const ObjectView *v,const float position[3],int close_draw)
{
    /* 06baa0 schedules 06bc4c inside player distance squared 2500.
       That pass bypasses the ordinary task gates. Keep its visible union
       in our single vehicle pass; simulation/contacts never use this test. */
    return close_draw || object_prop_visible(v,position[0],position[1],position[2]);
}
/* PSP draw-only cap, in addition to the original stage circle and wedge.
   Keep nearby-player traffic (including towing) and fail open for a frozen
   or invalid view. This never controls simulation, collision or spawning. */
static inline int traffic_distance_visible(const ObjectView *v,const float position[3],int close_draw)
{
    if(close_draw || !v || !v->valid)return 1;
    float dx=position[0]-v->eye[0],dy=position[1]-v->eye[1],dz=position[2]-v->eye[2];
    float distance2=dx*dx+dy*dy+dz*dz;
    return !isfinite(distance2) || distance2<=TRAFFIC_DRAW_DISTANCE*TRAFFIC_DRAW_DISTANCE;
}
void traffic_draw_world(Chars *,PathWorld *,const ObjectView *,const float planes[6][4]);
void traffic_draw_batch_mode(int enabled); /* diagnostic reference; default on */
#endif
