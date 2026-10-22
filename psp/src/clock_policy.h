#ifndef JGR_CLOCK_POLICY_H
#define JGR_CLOCK_POLICY_H
#include <psppower.h>
typedef struct {
    int cpu_before,bus_before,cpu_after,bus_after,applied,result;
} JgrClockResult;
/* Apply the ordinary default only below it. Never round a higher selection
 * down, construct an unsupported PLL request, or rewrite an already-333
 * clock: ARK's directly programmed PLL can exceed its Sony-reported value.
 * Unknown readings also leave firmware in control. No per-frame calls. */
static inline JgrClockResult jgr_clock_apply_defaults(void)
{
    JgrClockResult r={0};
    r.cpu_before=scePowerGetCpuClockFrequencyInt();
    r.bus_before=scePowerGetBusClockFrequencyInt();
    if(r.cpu_before>0 && r.cpu_before<333 && r.bus_before>0 && r.bus_before<=166) {
        r.applied=1;r.result=scePowerSetClockFrequency(333,333,166);
    }
    r.cpu_after=scePowerGetCpuClockFrequencyInt();
    r.bus_after=scePowerGetBusClockFrequencyInt();
    return r;
}
#define JGR_CLOCK_LOG_FORMAT "CLOCK phase=%s source=scePower cpu_mhz=%d bus_mhz=%d before_cpu_mhz=%d before_bus_mhz=%d applied_defaults=%d result=%d\n"
#define JGR_CLOCK_LOG_ARGS(phase,r) (phase),(r).cpu_after,(r).bus_after,(r).cpu_before,(r).bus_before,(r).applied,(r).result
#endif
