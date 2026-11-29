#ifndef JGR_STAGE_CLIP_PLANES_H
#define JGR_STAGE_CLIP_PLANES_H
#include <math.h>
#include <string.h>

#ifndef JGR_GRIND_RETAINED_VIEW_SCALE
#define JGR_GRIND_RETAINED_VIEW_SCALE 1.45f
#endif
/* Keep a margin for turns between ME snapshots. Commit all four side
   planes together, preserving the caller's original view on invalid input. */
static inline int grind_retained_side_planes(const float clip[16],float planes[6][4])
{
    float sides[4][4];
    for(unsigned p=0;p<4;p++){
        float scale=(p&1 ? -1.f:1.f)*(1.f/JGR_GRIND_RETAINED_VIEW_SCALE);
        float length2=0.f;
        for(unsigned k=0;k<4;k++){
            float value=clip[12+k]+scale*clip[(p/2)*4+k];
            sides[p][k]=value;
            if(k<3)length2+=value*value;
        }
        float length=sqrtf(length2);
        if(!(length>0.f) || !isfinite(length))return 0;
        for(unsigned k=0;k<4;k++){
            sides[p][k]/=length;
            if(!isfinite(sides[p][k]))return 0;
        }
    }
    memcpy(planes,sides,sizeof sides);
    return 1;
}
static inline void clip_planes(const float c[16],float view[6][4],float guard[6][4])
{
    for(int p=0;p<6;p++) {
        /* Side guard planes at 6x the view (the GE accepts about 8.5x): fewer
           batches cross them, so fewer triangles take the CPU clipping path. */
        float vn=0,gn=0,scale=p<4 ? (1.f/6.f):1.f,sign=(p&1) ? -1.f:1.f;
        for(int j=0;j<4;j++) {
            view[p][j]=c[12+j]+sign*c[(p/2)*4+j];
            guard[p][j]=c[12+j]+sign*scale*c[(p/2)*4+j];
            if(j<3){vn+=view[p][j]*view[p][j];gn+=guard[p][j]*guard[p][j];}
        }
        vn=sqrtf(vn);gn=sqrtf(gn);
        for(int j=0;j<4;j++){view[p][j]/=vn;guard[p][j]/=gn;}
    }
}
#endif
