#ifndef JGR_GRIND_WORK_H
#define JGR_GRIND_WORK_H
#include "savings_probe.h"
#include "gang_cost.h"
enum {GRIND_GRAPH,GRIND_PARENT,GRIND_AI,GRIND_ATTACHED,GRIND_SIGN_QUEUE,GRIND_SIGN_IMPORT,GRIND_TIMES};
enum {GRIND_ME_QUEUED,GRIND_ME_IMPORTED,GRIND_ME_LATE,GRIND_ME_BUSY,GRIND_ME_UNAVAILABLE,
      GRIND_ME_VERTICES,GRIND_CPU_VERTICES,GRIND_CPU_BONES,GRIND_COUNTERS};
typedef struct {unsigned us[GRIND_TIMES],work[GRIND_COUNTERS];GangCost gang;} GrindWork;
typedef struct {unsigned serial,frames,first,last;int zone;
    unsigned elapsed,cpu,player,camera,prepare,draw,gangs,ge;GrindWork detail;} GrindWorkWindow;
#if JGR_GRIND_FOCUS && JGR_FPS_LOGGING
#define GRIND_WORK_BYTES 8192u
#include <pspkernel.h>
typedef struct {unsigned kind,start;} GrindWorkScope;
void grind_work_add(unsigned,unsigned);
static inline void grind_work_leave(GrindWorkScope *s)
{grind_work_add(s->kind,sceKernelGetSystemTimeLow()-s->start);}
#define GRIND_SCOPE(name,kind) GrindWorkScope name __attribute__((cleanup(grind_work_leave)))={kind,sceKernelGetSystemTimeLow()}
int grind_work_pending(unsigned,GrindWork *);
unsigned grind_work_window_count(void);
int grind_work_window(unsigned,GrindWorkWindow *);
#else
#define GRIND_WORK_BYTES 0u
#define GRIND_SCOPE(name,kind) ((void)0)
#endif
#endif
