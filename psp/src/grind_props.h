#ifndef GRIND_PROPS_H
#define GRIND_PROPS_H
#include "player.h"
#include "object_view.h"
#include "zones.h"
#include "grind_signs_format.h"
#include "grind_render.h"
typedef struct GrindProps GrindProps;
/* A single view owns the selection used by prefetch and both material passes.
   The camera inputs stay live until the caller finishes drawing this view. */
typedef struct {
    GrindProps *props;
    const float (*planes)[4];
    const float *clip;
    const ObjectView *medium;
    float guard[6][4];
    unsigned char guard_valid,hide_draws,hide_signs,sign_count;
    struct {const CharPose *pose;unsigned frame,model;} lifts[2];
    struct {unsigned char placement,model;uint16_t hidden_meshes;unsigned frame;} signs[GRIND_SIGN_PLACEMENTS];
} GrindPropsView;
int grind_props_load(GrindProps **,Collision *);
void grind_props_free(GrindProps **);
void grind_props_reset(GrindProps *);
int grind_props_sector(GrindProps *,const Zones *,int);
void grind_props_bind_sector_masks(GrindProps *,const unsigned *);
const unsigned char *grind_props_residents(const GrindProps *);
void grind_props_animate_signs(GrindProps *,float dt);
void grind_props_skater_lighting(const GrindProps *);
int grind_props_tick(GrindProps *,const Player *);
void grind_props_contacts(GrindProps *,const Player *);
void grind_props_prepare_view(GrindPropsView *,GrindProps *,const float eye[3],const float planes[6][4],
                              const float clip[16],const ObjectView *medium,const ObjectView *large);
void grind_props_me_open(GrindProps *,unsigned budget);
void grind_props_me_cancel(GrindProps *);
void grind_props_me_close(GrindProps *);
void grind_props_me_offer(const GrindPropsView *,const float camera[16]);
void grind_props_prefetch(const GrindPropsView *);
void grind_props_draw(const GrindPropsView *,int pass,int advance);
#if GRIND_RENDER_PROFILING
void grind_props_info(const GrindProps *,unsigned out[6]);
#endif
#endif
