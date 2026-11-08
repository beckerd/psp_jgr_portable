#ifndef JGR_GE_WRITEBACK_H
#define JGR_GE_WRITEBACK_H
/* One live DIRECT list; begin follows sceGuStart, end follows sceGuFinish.
   The existing GE fence owns both its command and transient vertex memory. */
void ge_writeback_begin(void *arena);
void ge_writeback_end(void);
/* Build one ordered group before publishing it. Begin publishes preceding
   commands (e.g. the sky); end flushes all writes, including older transient
   allocations, and publishes the complete group. Neither call waits for GE.
   Scopes may nest; only the outer boundary publishes. */
#if defined(__PSP__) || defined(JGR_TEST_GE_WRITEBACK)
void ge_writeback_batch_begin(void);
void ge_writeback_batch_end(void);
void ge_writeback_city_begin(void);
/* City-only contract: commands/transients append to the current list and
   are filled before submission; retained payloads publish their own writes.
   Other renderers retain the full-cache publication contract above. */
void ge_writeback_city_append_begin(void);
void ge_writeback_city_end(void);
void ge_writeback_city_mode(unsigned mode);
#else
static inline void ge_writeback_batch_begin(void){}
static inline void ge_writeback_batch_end(void){}
static inline void ge_writeback_city_begin(void){}
static inline void ge_writeback_city_append_begin(void){}
static inline void ge_writeback_city_end(void){}
static inline void ge_writeback_city_mode(unsigned mode){(void)mode;}
#endif
enum { GE_CITY_STREAMED,GE_CITY_WHOLE,GE_CITY_CHUNKS,GE_CITY_MODES };
/* Geometry diagnostic only: retain normal cache publication/syscalls, but
   hold the GE at the list's initial stall until the complete frame exists. */
void ge_writeback_defer(int enabled,void *arena);
int ge_writeback_release(void);
void ge_writeback_profile(unsigned out[3]); /* publications, writeback us, active frames */
void ge_writeback_totals(unsigned out[3]);
void ge_writeback_range_totals(unsigned out[3]); /* range flushes, bytes, full flushes */
#endif
