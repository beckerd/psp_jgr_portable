#ifndef JGR_PATHPLAYER_PROFILE_H
#define JGR_PATHPLAYER_PROFILE_H
void pathplayer_near_mode(int enabled);
/* calls, far skips, body queries, limb queries, candidates, contacts,
   history resolves, snapshots, reach/body/query/history microseconds.
   Timers compile only in the hardware comparison build. */
void pathplayer_totals(unsigned out[12]);
#endif
