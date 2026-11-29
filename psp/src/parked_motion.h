#ifndef JGR_PARKED_MOTION_H
#define JGR_PARKED_MOTION_H

#include "collide.h"

typedef struct ParkedMotion ParkedMotion;
/* Changed poses only. The full row-major matrix is valid during the callback,
   including the original authored transform on return to rest or despawn. */
typedef void (*ParkedPose)(void *context,unsigned placement,const float *matrix);

ParkedMotion *parked_motion_create(Collision *world,unsigned placements,
    const float tuning[5],ParkedPose pose,void *context);
/* Append intact geometry in its authored transform. Caller rebuilds after
   the whole placement set; return 0 on success, as with col_append. */
int parked_motion_append(Collision *world,const ColTri *local,int count,const float matrix[16]);
/* Register after appending the authored intact mesh. The local triangles
   remain owned by the level bank until parked_motion_free. Returns success. */
int parked_motion_place(ParkedMotion *motion,unsigned placement,int first,
    const ColTri *local,int count,const float position[3],const int32_t base[3]);
/* Returns 1 if this module owns residency for this placement. */
int parked_motion_resident(ParkedMotion *motion,unsigned placement,int resident);
void parked_motion_contact(ParkedMotion *motion,int triangle);
int parked_motion_awake(const ParkedMotion *motion);
/* Advance before the next player query, with the last completed player position. */
void parked_motion_tick(ParkedMotion *motion,const float player[3]);
/* Authored stationary parts keep this transform while the body is tilted.
   NULL means the caller's current published transform already is the base. */
const float *parked_motion_base_matrix(const ParkedMotion *motion,unsigned placement);
void parked_motion_free(ParkedMotion **owner);

#endif
