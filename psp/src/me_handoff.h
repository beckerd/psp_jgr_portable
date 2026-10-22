#ifndef JGR_ME_HANDOFF_H
#define JGR_ME_HANDOFF_H
/* Same-EBOOT ownership receipt, never a file or a firmware capability probe.
 * Kernel startup writes REPLACED only after claiming the power handler.
 * Setup may publish RETIRED only after a confirmed stop AND module unload.
 * The resident game consumes it once before loading its own helper. */
#define JGR_ME_POWER_REPLACED 0x4a4d5001u
#define JGR_ME_POWER_RETIRED  0x4a4d5002u
#endif
