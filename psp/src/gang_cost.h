#ifndef JGR_GANG_COST_H
#define JGR_GANG_COST_H
#include "diagnostics.h"
/* Sample one rendered frame in eight. Timers only run inside gang_tick;
   nested navigation calls share one outer timer. No gameplay or I/O here. */
enum {GANG_COST_TOTAL,GANG_COST_NAV,GANG_COST_FLOOR,GANG_COST_OBSTACLE,GANG_COST_CONTACT,GANG_COST_PHASES};
typedef struct {unsigned key,us,calls,members;} GangCostFamily;
typedef struct {unsigned frames,us[GANG_COST_PHASES],calls[GANG_COST_PHASES];GangCostFamily family[8];} GangCost;
#if JGR_GRIND_FOCUS && JGR_FPS_LOGGING
typedef struct {unsigned start,phase,root,family,active;} GangCostScope;
GangCostScope gang_cost_enter(unsigned phase,unsigned kind,unsigned mode,unsigned members);
void gang_cost_leave(GangCostScope *);
#define GANG_COST_ROOT(name,kind,mode,members) GangCostScope name __attribute__((cleanup(gang_cost_leave)))=gang_cost_enter(GANG_COST_TOTAL,kind,mode,members)
#define GANG_COST_SCOPE(name,phase) GangCostScope name __attribute__((cleanup(gang_cost_leave)))=gang_cost_enter(phase,0,0,0)
#else
#define GANG_COST_ROOT(name,kind,mode,members) ((void)0)
#define GANG_COST_SCOPE(name,phase) ((void)0)
#endif
#endif
