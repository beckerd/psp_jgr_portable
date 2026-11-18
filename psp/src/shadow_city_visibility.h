#ifndef JGR_SHADOW_CITY_VISIBILITY_H
#define JGR_SHADOW_CITY_VISIBILITY_H
#include <math.h>

/* A render-frame snapshot of the sector and draw-range choices. No stage
   or renderer storage needs to survive a submitted shadow frame. */
typedef struct {
    unsigned sectors,mask[4];
    int restricted,use_range,bantam;
    float eye[3],forward_x,forward_z,ahead,radius;
} ShadowCityVisibility;

typedef struct {float offset_x,offset_z,radius2;} ShadowCityRange;
static inline ShadowCityRange shadow_city_range(const ShadowCityVisibility *v)
{
    ShadowCityRange range={0};
    if(v->use_range) {
        float fx=v->forward_x,fz=v->forward_z,length=sqrtf(fx*fx+fz*fz);
        if(length>.001f){fx/=length;fz/=length;}
        range.offset_x=fx*v->ahead;
        range.offset_z=fz*v->ahead;
        range.radius2=v->radius*v->radius;
    }
    return range;
}
static inline int shadow_city_visible(const ShadowCityVisibility *v,const ShadowCityRange *range,
                                      unsigned sector,const float position[3])
{
    if(sector>=v->sectors || (v->restricted && !(v->mask[sector/32]&(1u<<(sector%32)))))return 0;
    if(!v->use_range)return 1;
    float dx=position[0]-v->eye[0]-range->offset_x,dz=position[2]-v->eye[2]-range->offset_z;
    if(dx*dx+dz*dz>=range->radius2)return 0;
    if(v->bantam) {
        float d2=0;
        for(unsigned k=0;k<3;k++){float d=position[k]-v->eye[k];d2+=d*d;}
        if(d2>=400.f*400.f)return 0;
    }
    return 1;
}
#endif
