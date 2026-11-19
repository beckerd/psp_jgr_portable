#ifndef JGR_GARAGE_SHADOW_STREAM_H
#define JGR_GARAGE_SHADOW_STREAM_H
#include "garage_shadow.h"

typedef int (*GarageShadowStep)(void *job,GarageShadowSubmit capture,void *context);
/* Garage and movies share one optional producer. Only fill a job after frame
   returns true. A changed owner/tag discards stale results immediately. */
int garage_shadow_stream_frame(const void *owner,unsigned tag,const float view[16],int visible);
/* Job storage is isolated on complete cache lines and lives until terminal
   poll. Pointed-to immutable inputs must already be published for the ME. */
int garage_shadow_stream_submit(void *job,unsigned bytes,GarageShadowStep step);
void garage_shadow_stream_poll(void);
/* Returns 1 only when the pending ticket retains the assets. In that case
   the callback runs on the main thread after the terminal poll. */
int garage_shadow_stream_retire(const void *owner,void (*released)(void *),void *payload);
#endif
