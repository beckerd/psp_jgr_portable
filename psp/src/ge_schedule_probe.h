#ifndef JGR_GE_SCHEDULE_PROBE_H
#define JGR_GE_SCHEDULE_PROBE_H
#include "diagnostics.h"
#define GE_SCHEDULE_PROBE_BYTES (JGR_GE_SCHEDULE_PROBE ? 4160u:0u)
#if JGR_GE_SCHEDULE_PROBE
#include "fps_profile.h"
void ge_schedule_request(void);
int ge_schedule_running(void);
void ge_schedule_cancel(void);
void ge_schedule_logic_begin(void);
void ge_schedule_player_gpu(unsigned ending,int status);
void ge_schedule_scene(unsigned frame,unsigned stage,int eligible,const float clip[16]);
void ge_schedule_submit(void);
void ge_schedule_sample(const FpsProfileTotal *,const FpsProfileScene *,unsigned observer_started);
int ge_schedule_ready(void);
int ge_schedule_save(void);
void ge_schedule_status(char *out,unsigned bytes);
#endif
#endif
