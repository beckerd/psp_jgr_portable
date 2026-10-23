#ifndef JGR_TRAFFIC_ME_H
#define JGR_TRAFFIC_ME_H
#include "traffic_job.h"
typedef struct {PathWorld *world;float player[3],camera[3];unsigned submitted,ahead,invalidated;} TrafficMeTick;
/* CPU gameplay never waits for a traffic ticket. Prepare ahead, poll at the
   current tick, validate state, then publish exact current-tick collisions.
   Late jobs retain their isolated buffers until cancellation is acknowledged;
   the reference CPU tick handles that deadline, with a visible fallback count.
   Forget MUST fence before freeing/rebinding the world or immutable banks. */
TrafficMeTick traffic_me_begin(PathWorld *,const float player[3],const float camera[3]);
int traffic_me_finish(TrafficMeTick *);
void traffic_me_discard(TrafficMeTick *);
void traffic_me_prefetch(PathWorld *,const float player[3]);
void traffic_me_service(void); /* retire finished tickets even in pause/menu */
void traffic_me_forget(PathWorld *);
#endif
