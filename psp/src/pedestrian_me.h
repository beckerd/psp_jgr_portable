#ifndef JGR_PEDESTRIAN_ME_H
#define JGR_PEDESTRIAN_ME_H
#include <stddef.h>
/* Main thread only. A failed job is reset-fenced before returning zero.
   The caller then replays immutable inputs; no partial state is committed. */
int pedestrian_me_enabled(void);
void pedestrian_me_mode(int);
/* One main-thread-owned background batch. Borrowed inputs stay immutable;
   CPU may inspect immutable metadata, but must not read worker-written
   fields until finish returns, including cancellation fencing. */
int pedestrian_me_begin(int (*step)(void *),void *job,size_t bytes);
/* Optional successor, queued without joining. It may read/write the first
   job's results, but its own descriptor must occupy separate cache lines.
   No CPU access to either job's mutable fields until finish. If cancelled,
   finish returns zero after fencing BOTH; replay both from immutable inputs. */
int pedestrian_me_chain(int (*step)(void *),void *job,size_t bytes);
/* Poll returns -1 while either chained job still owns its buffers. Cancel
   requests a bounded-chunk stop; it never grants memory ownership. */
int pedestrian_me_poll(void);
void pedestrian_me_cancel(void);
int pedestrian_me_finish(void);
int pedestrian_me_execute(int (*step)(void *),void *job,size_t bytes);
typedef struct {unsigned batches,chunks,ticks,max_ticks,wait_us,fallbacks;} PedestrianMeProfile;
void pedestrian_me_profile(PedestrianMeProfile *);
void pedestrian_me_account(unsigned chunks,unsigned ticks,unsigned maximum,unsigned wait_us);
#endif
