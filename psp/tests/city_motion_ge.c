/* The preparation fixture supplies native GE/VFPU execution, comparison
   frames, invalidation/abandonment cases and in-flight replay checks.
   Add travel and turns around the slow hardware capture, then settle. */
#include <math.h>
static void city_motion_camera(unsigned frame,float eye[3],float *yaw)
{
    if(frame<16)return;
    unsigned step=frame<56 ? frame-16:39;
    float t=(float)step;
    eye[0]=915.51f+.5f*t;eye[1]=77.56f+4.f*sinf(t*.15f);eye[2]=-549.80f-t;
    *yaw=-2.718f+.025f*t;
}
#define JGR_TEST_CITY_CAMERA city_motion_camera
#include "city_prepare_ge.c"
