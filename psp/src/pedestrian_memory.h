#ifndef JGR_PEDESTRIAN_MEMORY_H
#define JGR_PEDESTRIAN_MEMORY_H
/* Fixed workspaces replace GU arena space, preserving the 32 MiB target. */
#define PED_LOGIC_WORK_BYTES (76u*1024u+1024u)
#define PED_RENDER_WORK_BYTES (12u*1024u+256u)
#define PED_OCCLUSION_WORK_BYTES 2112u
/* Includes the queue, dispatch, CPU bookkeeping and object alignment gaps. */
#define PED_TRANSPORT_WORK_BYTES 1024u
#define PED_ME_WORK_BYTES (PED_LOGIC_WORK_BYTES+PED_RENDER_WORK_BYTES+PED_OCCLUSION_WORK_BYTES+PED_TRANSPORT_WORK_BYTES)
#endif
