#ifndef JGR_PORTABLE_SCRATCH_H
#define JGR_PORTABLE_SCRATCH_H
#include <stdio.h>
#include <stddef.h>
#include <stdint.h>
/* Setup-only scratch storage. A stream stays in RAM until its pool runs out
 * of memory; streams that leave RAM share one spill file, so a pool never
 * holds more than one descriptor. PSP firmware limits how many files a device
 * may have open at once, and a file per stream exhausted that limit.
 * A pool outlives all its streams. */
#define JGR_SCRATCH_SPILL_FILE "setup-scratch.tmp"
#ifndef JGR_SCRATCH_DEFAULT_BUDGET
#define JGR_SCRATCH_DEFAULT_BUDGET (1024u*1024u)
#endif
typedef struct JgrScratchPool JgrScratchPool;
typedef struct JgrScratchReclaim {
    JgrScratchPool *pool;
    struct JgrScratchReclaim *previous;
    void (*release)(void *);
    void *context;
} JgrScratchReclaim;
struct JgrScratchPool {
    size_t budget,allocated,peak,headroom;
    /* The spill file is created by the first stream that leaves RAM, beside
     * that stream's private path, and removed when the last stream closes.
     * Streams own 64 KiB blocks of it; closed streams return theirs. */
    FILE *file;
    char *path;
    size_t file_position,file_bytes;
    uint16_t *free_block;
    unsigned blocks,free_blocks,free_capacity,spilled;
    int file_mode;
    unsigned spills,opens,streams;
    /* A separate, lazy read cache of up to 128 KiB covers spilled streams
     * together. It is released when the last stream closes or the pool is
     * settled, and is optional on OOM. */
    void *read_cache;
    void *first_stream;
    unsigned read_cache_failed;
    JgrScratchReclaim *reclaim;
    unsigned reclaiming;
    /* The first spill-file step that failed, and its errno at that moment. */
    const char *failure;
    int failure_error;
};
void jgr_scratch_init(JgrScratchPool *,size_t memory_budget);
/* Optional residency can yield before scratch spills or retries a failed
 * allocation. A zeroed caller-owned scope is consumed before its callback;
 * callbacks only free optional memory and never operate on scratch streams.
 * Scopes nest in LIFO order and must end before their storage goes away. */
int jgr_scratch_reclaim_begin(JgrScratchPool *,JgrScratchReclaim *,void (*)(void *),void *);
int jgr_scratch_reclaim_end(JgrScratchReclaim *);
/* The private path names the stream and selects the directory of the pool's
 * spill file. The path itself is never created, and an in-RAM stream never
 * touches the disk. The spill file is checked only before it is first opened:
 * anything other than a regular file under its name is refused. */
FILE *jgr_scratch_open(JgrScratchPool *,const char *private_path);
/* Close a stream and report a failure to close or remove the spill file when
 * this was the pool's last stream. Plain fclose releases the same storage but
 * does not report a spill file that could not be removed. */
int jgr_scratch_discard(JgrScratchPool *,FILE *);
/* Discard a completed temporary stream before reusing its public FILE. */
int jgr_scratch_reset(JgrScratchPool *,FILE *);
/* Completed in-RAM contents can be borrowed without copying. A view prevents
 * writes, reset and selective spilling until the matching unview call. */
const void *jgr_scratch_view(JgrScratchPool *,FILE *,size_t *size);
void jgr_scratch_unview(JgrScratchPool *,FILE *);
/* Configure the next outermost setup scope. Normal conversion may retain up
 * to 18 MiB while preserving allocator headroom; replay keeps the small pool.
 * Changing this with live scopes/streams is rejected. */
int jgr_scratch_setup_phase(unsigned phase);
/* Proven allocator space, including the unused portion of PSP's reserved
 * program heap. Host builds return SIZE_MAX (no platform heap estimate). */
size_t jgr_scratch_heap_available(void);
/* The first setup scope proves that space. A caller that decides by it
 * before any scope was opened (a resumed run) asks for the proof itself. */
void jgr_scratch_heap_prove(void);
/* The largest single allocation that space allows now. Much less than what
 * is available means long-lived blocks split the heap. 0 when it cannot be
 * told; host builds return SIZE_MAX. For failure reports. */
size_t jgr_scratch_heap_largest(void);
/* The setup worker is synchronous. Nested converter scopes share one budget
 * and one spill file; close a scope's own streams before leaving it. */
JgrScratchPool *jgr_scratch_begin(void);
int jgr_scratch_end(void);
/* The shared pool keeps cached pages of its spill file and the unwritten
 * ends of spilled streams in memory it took wherever the heap had room at
 * the time. Left in place, they split the heap after the buffers around
 * them are gone. A converter about to allocate a large working set while
 * streams of an earlier step are still open settles the pool first: both
 * go back to the heap and return when they are next needed. */
void jgr_scratch_settle(void);
/* A large allocation failed. Settle the pool, release optional residency
 * and move every stream that is not being viewed to the spill file. Returns
 * nonzero if that released memory, and the allocation is worth another
 * attempt. Not for use inside a scratch or reclaim callback, nor on another
 * thread than the pool's. */
int jgr_scratch_relieve(void);
/* The shared pool as the latest converter left it, for failure reports. */
typedef struct {
    size_t budget,allocated,peak,spill_bytes;
    unsigned streams,spills;
    const char *failure;
    int failure_error;
} JgrScratchState;
void jgr_scratch_state(JgrScratchState *);
/* Forget an earlier, tolerated failure before the next job starts. */
void jgr_scratch_mark(void);
#endif
