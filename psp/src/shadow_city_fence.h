#ifndef JGR_SHADOW_CITY_FENCE_H
#define JGR_SHADOW_CITY_FENCE_H
#include <math.h>
#include <stdint.h>

/* Keep the No. 540 fence clear of both ends of its casting volume. The
   converter and renderer must agree on these two adjusted sets of vertices. */
static inline void shadow_city_extend_fence(float (*v)[3], const uint16_t *indices,
                                           unsigned nv, unsigned ni, const float center[3],
                                           float *radius, int opposite)
{
    struct {float left[2],right[2];} corner[213]={0};
    for(unsigned i=0;i<ni;i+=3) {
        const float *a=v[indices[i]],*b=v[indices[i+1]],*c=v[indices[i+2]];
        float ux=b[0]-a[0],uy=b[1]-a[1],uz=b[2]-a[2];
        float vx=c[0]-a[0],vy=c[1]-a[1],vz=c[2]-a[2];
        float nx=uy*vz-uz*vy,ny=uz*vx-ux*vz,nz=ux*vy-uy*vx;
        float length=sqrtf(nx*nx+nz*nz);
        if(fabsf(ny)>=.005f*length)continue; /* Also skips zero-area faces. */
        /* The six panels behind the tower face negative Z. The four at the
           other end of the yard face positive X and Z in their own mesh. */
        if(opposite ? (nz<=.02f*length || nx<=.05f*length) : nz>=-.2f*length)continue;
        nx/=length;nz/=length;
        for(unsigned k=0;k<3;k++) {
            unsigned j=indices[i+k];
            if(!corner[j].left[1] || nx<corner[j].left[0]) {
                corner[j].left[0]=nx;corner[j].left[1]=nz;
            }
            if(!corner[j].right[1] || nx>corner[j].right[0]) {
                corner[j].right[0]=nx;corner[j].right[1]=nz;
            }
        }
    }
    float radius2=(*radius)*(*radius);
    for(unsigned j=0;j<nv;j++) {
        if(!corner[j].left[1])continue;
        /* The opposite cap faces the positive quadrant. One translation
           clears all four panels and preserves its collinear triangles. */
        if(opposite) {
            v[j][0]+=2.f;v[j][2]+=2.f;
        } else {
            /* Move a corner two units perpendicular to both adjacent panels. */
            float nx=corner[j].left[0]+corner[j].right[0];
            float nz=corner[j].left[1]+corner[j].right[1];
            float scale=4.f/(nx*nx+nz*nz);
            v[j][0]+=nx*scale;v[j][2]+=nz*scale;
        }
        float dx=v[j][0]-center[0],dy=v[j][1]-center[1],dz=v[j][2]-center[2];
        radius2=fmaxf(radius2,dx*dx+dy*dy+dz*dz);
    }
    if(radius2>(*radius)*(*radius))(*radius)=nextafterf(sqrtf(radius2),INFINITY);
}

#endif
