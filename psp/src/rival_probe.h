#ifndef JGR_RIVAL_PROBE_H
#define JGR_RIVAL_PROBE_H
#include "diagnostics.h"
#define RIVAL_PROBE_ACTORS 4u
typedef struct {
    unsigned slot,member,kind,model,handled,words,batches,vertices,triangles;
    unsigned calls,direct_draws,blocked_calls,blocked_draws;
} RivalProbeActor;
typedef struct {unsigned mode,count,overflow;RivalProbeActor actor[RIVAL_PROBE_ACTORS];} RivalProbeFrame;
#if JGR_RIVAL_TEST
void rival_probe_select(unsigned mode);
void rival_probe_reset(void);
void rival_probe_begin(unsigned slot,unsigned member,unsigned kind,unsigned model);
void rival_probe_end(unsigned handled);
void rival_probe_packet(unsigned words,unsigned batches,unsigned vertices,unsigned triangles);
const void *rival_probe_call(const void *commands);
int rival_probe_draw(int count);
void rival_probe_snapshot(RivalProbeFrame *out);
#else
#define rival_probe_select(mode) ((void)0)
#define rival_probe_reset() ((void)0)
#define rival_probe_begin(slot,member,kind,model) ((void)0)
#define rival_probe_end(handled) ((void)0)
#define rival_probe_packet(words,batches,vertices,triangles) ((void)0)
#define rival_probe_call(commands) (commands)
#define rival_probe_draw(count) (count)
#endif
#endif
