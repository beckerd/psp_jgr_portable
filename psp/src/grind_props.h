#ifndef GRIND_PROPS_H
#define GRIND_PROPS_H
#include "player.h"
#include "object_view.h"
#include "zones.h"
typedef struct GrindProps GrindProps;
int grind_props_load(GrindProps **,Collision *);
void grind_props_free(GrindProps **);
void grind_props_reset(GrindProps *);
void grind_props_sector(GrindProps *,const Zones *,int);
void grind_props_skater_lighting(const GrindProps *);
int grind_props_tick(GrindProps *,const Player *);
void grind_props_contacts(GrindProps *,const Player *);
void grind_props_prefetch(GrindProps *,const float eye[3],const ObjectView *medium);
void grind_props_draw(GrindProps *,const float eye[3],const float planes[6][4],const float clip[16],
                      const ObjectView *medium,const ObjectView *large,int pass,int advance);
void grind_props_info(const GrindProps *,unsigned out[6]);
#endif
