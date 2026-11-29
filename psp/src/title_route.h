#ifndef JGR_TITLE_ROUTE_H
#define JGR_TITLE_ROUTE_H
#include "charpose.h"
#include "skatefx.h"
#include "scene.h"
#include <stdio.h>

/* Original fixed title performance. No collision/physics reconstruction.
   All public calls belong to the main thread. PSP routes share one reader;
   cache_storage owns both 33-frame buffers while cache names the current
   one. Free/resume drain pending reads before retiring their file/storage. */
typedef struct {
    unsigned char *image;
    unsigned char *cache;FILE *file;
    unsigned char *cache_storage;
    struct TitleRoutePrefetch *prefetch;
    struct TitleFlight *flight; /* populated only for taggable chase opponents */
    char path[128];
    unsigned cache_first,cache_count;
    unsigned count,character,stride,nchannels;
    unsigned section[3]; /* optional three-part recorded performance; zero for titles */
    int has_water_point;
    const float *base;
    const unsigned *channels;
} TitleRoute;
typedef struct {
    float pos[3];int angle[3],state;
    SceneCamera camera;CharPose pose[20];
    unsigned tick,part,spray_variant;SkateInput effects;
    float water_point[3]; /* TRT3: original +54c ray result for moving rivals */
} TitleSample;
int title_route_load(TitleRoute *route,const char *path);
int title_route_load_chase(TitleRoute *route,const char *path);
void title_route_free(TitleRoute *route);
void title_route_resume(TitleRoute *route);
/* Same completed movement/camera/effect fields, without unpacking 20 poses. */
int title_route_movement(TitleRoute *route,unsigned frame,TitleSample *sample);
/* Chase handoff uses only pose-independent control, transform and camera heading. */
int title_route_chase_movement(TitleRoute *route,unsigned frame,TitleSample *sample);
int title_route_sample(TitleRoute *route,unsigned frame,float fraction,TitleSample *sample);
#endif
