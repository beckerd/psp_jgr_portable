#ifndef JGR_GEOMETRY_PROBE_SHARED_H
#define JGR_GEOMETRY_PROBE_SHARED_H
#include <stdint.h>
/* Raw hardware offsets. Physical PSP controls confirm the SDK structure:
   0x0c internal stalls, 0x10 memory stalls; there is no total at 0x0c.
   The historical SDK reader copies 21 words into a 20-word structure.
   Retain our bounded raw image, leaving its extra 0x50 word uninterpreted. */
#define JGR_HW_COUNTERS 20u
enum { JGR_HW_CLAIM=1,JGR_HW_STAMP,JGR_HW_RELEASE };
typedef struct {
    uint32_t raw[JGR_HW_COUNTERS]; /* 0x04 through 0x50 */
    uint32_t time_us,preempt_intr,preempt_thread;
} JgrHwStamp;
typedef struct {
    uint32_t requested;
    int32_t syscall_number,status;
    JgrHwStamp stamp;
} JgrHwShared;
#endif
