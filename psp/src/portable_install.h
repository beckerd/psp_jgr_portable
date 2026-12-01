#ifndef JGR_PORTABLE_INSTALL_H
#define JGR_PORTABLE_INSTALL_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "portable_crc32.h"

enum {
    JGR_INSTALL_OK=0, JGR_INSTALL_IO=-1, JGR_INSTALL_PLAN=-2,
    JGR_INSTALL_DISC=-3, JGR_INSTALL_CHECKSUM=-4, JGR_INSTALL_SPACE=-5,
    JGR_INSTALL_INCOMPLETE=-6, JGR_INSTALL_CANCELLED=-7
};
enum { JGR_INSTALL_COPY=1, JGR_INSTALL_TEX2D=2, JGR_INSTALL_LIST2D=3 };
enum {
    JGR_INSTALL_PHASE_PLAN=0, JGR_INSTALL_PHASE_CLEANUP,
    JGR_INSTALL_PHASE_SCAN, JGR_INSTALL_PHASE_SPACE, JGR_INSTALL_PHASE_DISC,
    JGR_INSTALL_PHASE_CONVERT, JGR_INSTALL_PHASE_VERIFY,
    JGR_INSTALL_PHASE_PUBLISH, JGR_INSTALL_PHASE_DONE
};
/* Setup-only cumulative wall times. Read includes raw-sector validation and
 * unpacking; write includes the final flush/close. No timing runs in gameplay. */
typedef struct {
    uint64_t bytes,read_us,write_us,hash_us,callback_us,publish_us;
    unsigned files,chunks,bulk_chunks,max_chunk;
} JgrInstallCopyStats;
typedef struct {
    uint64_t drain_us;
    unsigned queued,published,overlapped_jobs;
} JgrInstallPipelineStats;
/* Converter wall time includes its internal phases; do not add these totals
 * to the stage/replay counters. Flush, verification and publication are the
 * separate installer work after conversion. Setup-only, file boundaries. */
typedef struct {
    uint64_t convert_us,flush_us,verify_us,publish_us,bytes;
    unsigned started,completed,failed;
} JgrInstallWorkGroup;
typedef struct {JgrInstallWorkGroup city,replay;} JgrInstallWorkStats;
void jgr_install_work_stats(JgrInstallWorkStats *);
/* The same counters for one recipe operation, and the wall time of each
 * installer phase. Collected in device setup builds for the setup log. */
#define JGR_INSTALL_OPERATIONS 97u
int jgr_install_operation_stats(unsigned operation,JgrInstallWorkGroup *);
/* File calls made while an operation's conversions ran: their time, count
 * and bytes, with bytes read from the disc image apart. Audio copied beside
 * a conversion by the worker thread is charged to that conversion. */
typedef struct {uint64_t microseconds,read_bytes,write_bytes,source_bytes;uint32_t calls;} JgrInstallWorkIo;
int jgr_install_operation_io(unsigned operation,JgrInstallWorkIo *);
void jgr_install_phase_stats(uint64_t microseconds[JGR_INSTALL_PHASE_DONE+1]);
/* Visibility files (operation 62): processor time preparing a city, ranking
 * it and waiting for the Media Engine, how many were ranked by the slower
 * scan for want of memory, and what became of the rankings lent to the
 * worker. stopped names why lending ended: 1 an earlier run ended while the
 * worker ranked, 2 it did not finish or left its workspace changed, 3 it did
 * not confirm stopping, 4 the processor had to wait too long for it, 5 its
 * rows were wrong. */
typedef struct {
    uint64_t prepare_us,rank_us,wait_us;
    unsigned files,scanned,lent,accepted,rejected,ahead;
    int stopped;
} JgrInstallVisibilityStats;
typedef struct {
    int status;
    unsigned total,available,written,reused,missing;
    uint64_t completed_bytes,required_bytes;
    char file[192],detail[192];
    /* CONVERT counts newly written outputs / outputs needing preparation;
     * SCAN and VERIFY count all entries, including reused files. */
    unsigned phase,phase_current,phase_total;
    JgrInstallCopyStats copy;
    JgrInstallPipelineStats pipeline;
    JgrInstallVisibilityStats visibility;
    /* While the audio copier runs, `copier` is its own count of the files it
     * has finished (jgr_copy_worker_live), of which `written` already holds
     * copier_files: a display on another thread can count the others before
     * the installer does. NULL when no copier runs. */
    const volatile unsigned *copier;
    unsigned copier_files;
} JgrInstallResult;
/* Return nonzero to continue. Callback runs between bounded chunks. */
typedef int (*JgrInstallProgress)(const JgrInstallResult *,void *);
/* Manifest rows checked in this invocation, including a definitive CRC
 * mismatch in the last row. A read error is never recorded as a mismatch. */
typedef struct {unsigned files;uint32_t crc;int last_mismatch;} JgrInstallPrefix;
static inline void jgr_install_prefix_add(JgrInstallPrefix *prefix,const char *name,
                                          uint32_t bytes,uint32_t checksum)
{
    const uint32_t fields[]={bytes,checksum};
    uint32_t crc=jgr_crc32_add(~prefix->crc,name,strlen(name)+1);
    prefix->crc=~jgr_crc32_add(crc,fields,sizeof fields);
    prefix->files++;
}
/* Invoked only after the installed-pack check fails. All generated outputs are
   verified before a manifest is published. A valid installed pack needs no
   disc access. allow_incomplete is for developer converter tests only; a
   partial run always returns INCOMPLETE and never publishes a manifest. */
int jgr_install_run(const char *root,const char *plan_path,const char *gdi_path,
                    int allow_incomplete,JgrInstallProgress progress,void *user,
                    JgrInstallResult *result);
int jgr_install_run_after_check(const char *root,const char *plan_path,const char *gdi_path,
                    int allow_incomplete,JgrInstallProgress progress,void *user,
                    JgrInstallResult *result,const JgrInstallPrefix *prefix);
const char *jgr_install_error(int status);
#endif
