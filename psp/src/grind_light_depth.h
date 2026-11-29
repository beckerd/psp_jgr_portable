#ifndef JGR_GRIND_LIGHT_DEPTH_H
#define JGR_GRIND_LIGHT_DEPTH_H
/* Foreground portions of Grind Square's scrolling trim and its end fittings.
   Intervals are triangle numbers in the fingerprinted bank. Other faces of
   the same fixtures remain at their original depth, including the free sides
   of the long angled strips. Fittings cover real geometry and still write Z. */
typedef struct {unsigned char first,end;} GrindLightSpan;
typedef struct {unsigned char bias; GrindLightSpan spans[2];} GrindLightDepth;
static const GrindLightDepth grind_light_depth[47]={
    [1]={1,{{0,2}}}, [6]={2,{{0,6}}}, [8]={2,{{4,6}}},
    [23]={2,{{0,6}}}, [28]={1,{{0,4}}}, [38]={1,{{1,2}}},
    [43]={2,{{2,6}}}, [44]={3,{{0,8}}},
    [45]={1,{{24,32}}}, [46]={2,{{2,6},{8,9}}},
};
#endif
