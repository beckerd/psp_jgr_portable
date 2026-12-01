#ifndef JGR_PORTABLE_SETUP_IO_H
#define JGR_PORTABLE_SETUP_IO_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>
/* Memory Stick access for first-launch setup on the PSP: descriptor quota,
 * block reads and accounting. See portable_setup_io.c. Other builds use the
 * C library as it is and report nothing. */
#ifndef JGR_DEVICE_SETUP
#define JGR_DEVICE_SETUP 0
#endif
#define JGR_SETUP_IO_NAME 40
enum {
    JGR_SETUP_IO_OPEN,JGR_SETUP_IO_CLOSE,JGR_SETUP_IO_STAT,JGR_SETUP_IO_REMOVE,
    JGR_SETUP_IO_RENAME,JGR_SETUP_IO_DIRECTORY,JGR_SETUP_IO_SEEK,JGR_SETUP_IO_READ,
    JGR_SETUP_IO_WRITE,JGR_SETUP_IO_KINDS
};
/* What a call worked on: the user's disc image, the conversion instructions,
 * finished assets and those still being written (audio apart, in its own
 * folder), the scratch spill file, other temporary files, anything else. */
enum {
    JGR_SETUP_IO_SOURCE,JGR_SETUP_IO_RECIPE,JGR_SETUP_IO_ASSET,JGR_SETUP_IO_STAGED,
    JGR_SETUP_IO_AUDIO,JGR_SETUP_IO_AUDIO_STAGED,JGR_SETUP_IO_SPILL,JGR_SETUP_IO_CACHE,
    JGR_SETUP_IO_OTHER,JGR_SETUP_IO_CLASSES
};
typedef struct {
    /* Files setup may hold open on this device, measured once by opening an
     * existing file until the firmware refuses. 0: no limit was reached. */
    int limit;
    /* Descriptors held now and at most, and the most files setup had open
     * at once counting those parked. */
    int open,peak,wanted;
    /* Calls the firmware refused for lack of a descriptor, how many of them
     * succeeded once a file was parked or another thread finished, files
     * parked, and refusals that stayed final. */
    unsigned refused,recovered,parked,denied;
    /* Unexpected failures in the whole run and since the last mark, and the
     * first since the mark: the firmware's own result, the call, the file
     * and the thread. */
    unsigned errors,failures;
    int result,worker;
    char operation[8],name[JGR_SETUP_IO_NAME];
    /* Calls answered without the card: reads from blocks already held, seeks
     * of files opened for reading, and fstat of open files. */
    unsigned spared_reads,spared_seeks,spared_stats;
    /* Firmware calls, those moving less than 4 KiB, bytes moved, time spent. */
    struct {uint32_t calls,small;uint64_t bytes,microseconds;} work[JGR_SETUP_IO_CLASSES][JGR_SETUP_IO_KINDS];
} JgrSetupIoState;
/* Running totals, for charging file work to the job that caused it. */
typedef struct {uint64_t microseconds,read_bytes,write_bytes,source_bytes;uint32_t calls;} JgrSetupIoTotals;
/* Setup holds this many descriptors when it copies audio beside model
 * conversion. With fewer it would keep parking files, so it copies in turn. */
#define JGR_SETUP_IO_PARALLEL_FILES 9
/* Test builds (JGR_SETUP_IO_TRACE): read sizes from under 1 KiB to 64 KiB
 * and more, and block sizes from 4 KiB to 64 KiB that were costed. */
#define JGR_SETUP_IO_SIZES 8u
#define JGR_SETUP_IO_TRIALS 5u
#if defined(__PSP__) && JGR_DEVICE_SETUP
/* Call on the setup thread with a file that already exists on the card. */
void jgr_setup_io_begin(const char *existing_file);
/* Forget the previous first failure; the next one names the current job. */
void jgr_setup_io_mark(void);
void jgr_setup_io_state(JgrSetupIoState *);
void jgr_setup_io_totals(JgrSetupIoTotals *);
/* Names of the files open now, or open when the first failure happened,
 * separated by '|'. Returns the text length. */
size_t jgr_setup_io_files(char *out,size_t size,int at_failure);
#else
static inline void jgr_setup_io_begin(const char *existing_file){(void)existing_file;}
static inline void jgr_setup_io_mark(void){}
static inline void jgr_setup_io_state(JgrSetupIoState *state){memset(state,0,sizeof *state);}
static inline void jgr_setup_io_totals(JgrSetupIoTotals *totals){memset(totals,0,sizeof *totals);}
static inline size_t jgr_setup_io_files(char *out,size_t size,int at_failure)
{(void)at_failure;if(size)*out=0;return 0;}
#endif
#endif
