/* The outcome of first-launch setup for data/log/setup.log. */
#include "portable_assets.h"
#include "portable_setup_report.h"
#include "portable_models_jobs.h"
#include "portable_stage.h"
#include "portable_replay_session.h"
#include "portable_scratch.h"
#include "portable_setup_io.h"
#if JGR_SETUP_ME
#include "portable_setup_me.h"
#endif

static unsigned ms(uint64_t microseconds){return (unsigned)((microseconds+500u)/1000u);}
void jgr_setup_report(FILE *log,int status,const JgrInstallResult *r,unsigned seconds)
{
    static const char *const phases[]={"plan","cleanup","scan","space","disc","convert","verify","publish"};
    static const char *const kinds[JGR_SETUP_IO_KINDS]={"open","close","stat","remove","rename","directory","seek","read","write"};
    static const char *const classes[JGR_SETUP_IO_CLASSES]={"source","recipe","assets","new-assets","audio","new-audio","spill","cache","other"};
    fprintf(log,"SETUP_RESULT status=%d seconds=%u total=%u written=%u reused=%u missing=%u bytes=%llu\n",
        status,seconds,r->total,r->written,r->reused,r->missing,(unsigned long long)r->completed_bytes);
    JgrSetupIoState io;jgr_setup_io_state(&io);
    fprintf(log,"SETUP_FILES limit=%d open=%d peak=%d wanted=%d refused=%u recovered=%u parked=%u denied=%u errors=%u",
        io.limit,io.open,io.peak,io.wanted,io.refused,io.recovered,io.parked,io.denied,io.errors);
    if(io.result){
        char held[512];jgr_setup_io_files(held,sizeof held,1);
        fprintf(log," first=%s result=%08x name=%s thread=%s held=%s",io.operation,(unsigned)io.result,
            io.name,io.worker?"audio":"setup",held);
    }
    fputc('\n',log);
    fprintf(log,"SETUP_SPARED reads=%u seeks=%u stats=%u\n",io.spared_reads,io.spared_seeks,io.spared_stats);
#ifdef JGR_SETUP_IO_TRACE
    extern const char *jgr_setup_io_trace(void);
    extern unsigned jgr_setup_io_request_sizes(unsigned,unsigned);
    extern void jgr_setup_io_trial(unsigned,unsigned,unsigned *,unsigned *);
    extern void jgr_setup_io_job_work(unsigned,unsigned,unsigned,unsigned *,unsigned *);
    extern int jgr_setup_io_name(unsigned,const char **,unsigned [5],unsigned [2]);
    for(unsigned i=0;i<48u;i++){
        const char *name;unsigned counts[5],kib[2];
        if(jgr_setup_io_name(i,&name,counts,kib))
            fprintf(log,"SETUP_IO_NAME %s opens=%u read=%u/%ukib/%usmall write=%u/%ukib/%usmall\n",
                name,counts[0],counts[1],kib[0],counts[2],counts[3],kib[1],counts[4]);
    }
    fprintf(log,"SETUP_IO_TRACE\n%s",jgr_setup_io_trace());
    for(unsigned op=0;op<100u;op++)for(unsigned c=0;c<JGR_SETUP_IO_CLASSES;c++){
        unsigned total=0;
        for(unsigned i=0;i<JGR_SETUP_IO_KINDS;i++){unsigned calls,time;jgr_setup_io_job_work(op,c,i,&calls,&time);total+=calls;}
        if(total<200u)continue;
        fprintf(log,"SETUP_IO_JOB op=%u files=%s",op,classes[c]);
        for(unsigned i=0;i<JGR_SETUP_IO_KINDS;i++){
            unsigned calls,time;jgr_setup_io_job_work(op,c,i,&calls,&time);
            if(calls)fprintf(log," %s=%u/%ums",kinds[i],calls,time);
        }
        fputc('\n',log);
    }
    for(unsigned c=0;c<JGR_SETUP_IO_CLASSES;c++){
        unsigned requests=0;
        for(unsigned i=0;i<JGR_SETUP_IO_SIZES;i++)requests+=jgr_setup_io_request_sizes(c,i);
        if(!requests)continue;
        fprintf(log,"SETUP_IO_SIZES files=%s",classes[c]);
        for(unsigned i=0;i<JGR_SETUP_IO_SIZES;i++)fprintf(log," %s%uk=%u",i?"":"under",i?1u<<(i-1u):1u,jgr_setup_io_request_sizes(c,i));
        fprintf(log,"\nSETUP_IO_BLOCKS files=%s",classes[c]);
        for(unsigned i=0;i<JGR_SETUP_IO_TRIALS;i++){
            unsigned calls,kib;jgr_setup_io_trial(c,i,&calls,&kib);
            fprintf(log," %uk=%u/%ukib",4u<<i,calls,kib);
        }
        fputc('\n',log);
    }
#endif
    JgrScratchState scratch;jgr_scratch_state(&scratch);
    size_t heap=jgr_scratch_heap_available(),largest=jgr_scratch_heap_largest();
    fprintf(log,"SETUP_SCRATCH budget=%u allocated=%u peak=%u streams=%u spills=%u spill_bytes=%u heap_free=%u heap_largest=%u failure=%s errno=%d\n",
        (unsigned)scratch.budget,(unsigned)scratch.allocated,(unsigned)scratch.peak,scratch.streams,scratch.spills,
        (unsigned)scratch.spill_bytes,heap>0xffffffffu?0xffffffffu:(unsigned)heap,
        largest>0xffffffffu?0xffffffffu:(unsigned)largest,
        scratch.failure?scratch.failure:"none",scratch.failure_error);
    uint64_t phase[JGR_INSTALL_PHASE_DONE+1];jgr_install_phase_stats(phase);
    fprintf(log,"SETUP_TIME");
    for(unsigned i=0;i<sizeof phases/sizeof *phases;i++)fprintf(log," %s_ms=%u",phases[i],ms(phase[i]));
    fputc('\n',log);
    for(unsigned op=0;op<JGR_INSTALL_OPERATIONS;op++){
        JgrInstallWorkGroup w;
        if(jgr_install_operation_stats(op,&w) || !w.started)continue;
        JgrInstallWorkIo io_work={0};jgr_install_operation_io(op,&io_work);
        fprintf(log,"SETUP_OP op=%u files=%u failed=%u bytes=%llu convert_ms=%u flush_ms=%u verify_ms=%u publish_ms=%u"
            " io_ms=%u io_calls=%u read_kib=%u source_kib=%u write_kib=%u\n",
            op,w.completed,w.failed,(unsigned long long)w.bytes,ms(w.convert_us),ms(w.flush_us),ms(w.verify_us),ms(w.publish_us),
            ms(io_work.microseconds),(unsigned)io_work.calls,(unsigned)(io_work.read_bytes>>10),
            (unsigned)(io_work.source_bytes>>10),(unsigned)(io_work.write_bytes>>10));
    }
    /* Calls/milliseconds per kind of file; reads and writes add KiB moved
     * and how many calls moved less than 4 KiB. */
    for(unsigned c=0;c<JGR_SETUP_IO_CLASSES;c++){
        unsigned calls=0;
        for(unsigned i=0;i<JGR_SETUP_IO_KINDS;i++)calls+=io.work[c][i].calls;
        if(!calls)continue;
        fprintf(log,"SETUP_IO files=%s",classes[c]);
        for(unsigned i=0;i<JGR_SETUP_IO_KINDS;i++){
            if(!io.work[c][i].calls)continue;
            fprintf(log," %s=%u/%ums",kinds[i],(unsigned)io.work[c][i].calls,ms(io.work[c][i].microseconds));
            if(i==JGR_SETUP_IO_READ || i==JGR_SETUP_IO_WRITE)
                fprintf(log,"/%ukib/%usmall",(unsigned)(io.work[c][i].bytes>>10),(unsigned)io.work[c][i].small);
        }
        fputc('\n',log);
    }
    const JgrInstallCopyStats *c=&r->copy;
    fprintf(log,"SETUP_COPY files=%u bytes=%llu chunks=%u read_ms=%u write_ms=%u hash_ms=%u callback_ms=%u publish_ms=%u queued=%u overlapped_jobs=%u drain_ms=%u\n",
        c->files,(unsigned long long)c->bytes,c->chunks,ms(c->read_us),ms(c->write_us),ms(c->hash_us),ms(c->callback_us),
        ms(c->publish_us),r->pipeline.queued,r->pipeline.overlapped_jobs,ms(r->pipeline.drain_us));
    JgrModelsStats m;jgr_models_stats(&m);
    fprintf(log,"SETUP_MODELS jobs=%u rows=%u textures=%u hits=%u total_ms=%u geometry_ms=%u finish_ms=%u pack_ms=%u texture_ms=%u prepare_ms=%u wait_ms=%u cpu_texture_ms=%u scratch_peak=%u spills=%u\n",
        m.jobs,m.rows,m.textures,m.cache_hits,ms(m.total_us),ms(m.geometry_us),ms(m.finish_us),ms(m.pack_us),
        ms(m.texture_us),ms(m.prepare_us),ms(m.wait_us),ms(m.cpu_texture_us),(unsigned)m.scratch_peak,m.spills);
    JgrStageStats city;jgr_stage_stats(&city);
    fprintf(log,"SETUP_CITY jobs=%u completed=%u failed=%u total_ms=%u input_ms=%u geometry_ms=%u texture_ms=%u assembly_ms=%u postprocess_ms=%u output_bytes=%llu\n",
        city.jobs,city.completed,city.failed,ms(city.total_us),ms(city.input_us),ms(city.geometry_us),ms(city.texture_us),
        ms(city.assembly_us),ms(city.postprocess_us),(unsigned long long)city.output_bytes);
    JgrReplayStats replay;jgr_replay_stats(&replay);
    fprintf(log,"SETUP_REPLAY jobs=%u native=%u interpreted=%u failed=%u total_ms=%u tables_ms=%u bootstrap_ms=%u setup_ms=%u generation_ms=%u packing_ms=%u copy_ms=%u output_bytes=%llu\n",
        replay.jobs,replay.native_jobs,replay.interpreted_jobs,replay.failures,ms(replay.total_us),ms(replay.tables_us),
        ms(replay.bootstrap_us),ms(replay.setup_us),ms(replay.generation_us),ms(replay.packing_us),ms(replay.copy_us),
        (unsigned long long)replay.output_bytes);
    const JgrInstallVisibilityStats *v=&r->visibility;
    fprintf(log,"SETUP_VISIBILITY files=%u scanned=%u lent=%u accepted=%u rejected=%u ahead=%u stopped=%d prepare_ms=%u rank_ms=%u wait_ms=%u\n",
        v->files,v->scanned,v->lent,v->accepted,v->rejected,v->ahead,v->stopped,ms(v->prepare_us),ms(v->rank_us),ms(v->wait_us));
#if JGR_SETUP_ME
    JgrSetupMeStats me;jgr_setup_me_stats(&me);
    fprintf(log,"SETUP_ME available=%u active=%u disabled=%u load_error=%d boot_status=%d jobs=%llu completed=%llu cancelled=%llu timeouts=%llu cache_ms=%u wait_ms=%u\n",
        me.available,me.active,me.disabled,me.load_error,me.boot_status,(unsigned long long)me.jobs,
        (unsigned long long)me.completed,(unsigned long long)me.cancelled,(unsigned long long)me.timeouts,
        ms(me.cache_us),ms(me.wait_us));
#endif
}
