#ifndef JGR_ENEMY_BODY_OVERLAP_H
#define JGR_ENEMY_BODY_OVERLAP_H
#include <math.h>
#include "player_body.h"
/* player_body_sphere_overlap for the enemies' contact tests, which ask it
   about a dozen points of a flame and twenty spheres of the body each.
   The source's test sums the squares with two multiply-adds, takes the
   root and compares it with the summed radii. For radii of 1 to 2^60
   together and an offset within twice that on every axis the squares
   cannot overflow; the plain sum of them and the source's (three terms of
   one sign, each operation rounded once in either) lie within a few parts
   in ten million of each other, the root is rounded once and the product
   of the radii once. A pair a thousandth clear of touching, either way, is
   therefore decided as the source decides it, and only the pairs in
   between, and anything odd, take the source's test. A pair outside that
   cube, as most pairs are, gets player_body_sphere_overlap's own early
   answer here, by the same comparisons, and is not handed on. */
static inline int enemy_body_sphere_overlap(const float a[4],const float b[4])
{
    float x=a[0]-b[0],y=a[1]-b[1],z=a[2]-b[2],radius=a[3]+b[3];
    if(radius>=1.f && radius<=0x1p60f && isfinite(x) && isfinite(y) && isfinite(z)) {
        if(fabsf(x)>radius*2.f || fabsf(y)>radius*2.f || fabsf(z)>radius*2.f)return 0;
        float plain=x*x+y*y+z*z,limit=radius*radius;
        if(plain>limit*1.001f)return 0;
        if(plain<limit*.999f)return 1;
    }
    return player_body_sphere_overlap(a,b);
}
#endif
