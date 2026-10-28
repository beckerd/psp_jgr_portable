#include "geometry_probe.h"
#if JGR_GEOMETRY_PROBE
#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <psppower.h>
#include <stdio.h>
#include <string.h>
#include "crash.h"
#include "me.h"
#include "audio.h"
#include "fps_profile.h"
#define PROBE_FRAMES 8u
typedef struct {
    unsigned raw[JGR_HW_COUNTERS],clean[JGR_HW_COUNTERS];
    unsigned us,clean_us,segments,interrupted,interrupt_preempts,thread_preempts;
} ProbePhase;
typedef struct {
    ProbePhase phase[CITY_PHASE_COUNT];
    unsigned frame,stage,deferred,hash,batches,tested,classified,clipped,draws;
    unsigned health_ok,calibration_us,calibration_cpu,calibration_memory;
    int error,cpu_mhz,bus_mhz,me,audio;
    unsigned me_stops,audio_timeouts,audio_fallbacks;
    float eye[3],clip[16];
    unsigned wall_us[CITY_PHASE_COUNT];
} ProbeFrame;
typedef struct {
    unsigned frame,stage,health_ok,hash,tested,classified,clipped,draws;
    unsigned wall_us[CITY_PHASE_COUNT];float clip[16];
} ProbeBaseline;
static struct {
    ProbeFrame frame[PROBE_FRAMES],scene;
    ProbeBaseline baseline[PROBE_FRAMES];
    JgrHwStamp last;
    unsigned count,requested,active,phase,ready,slot,saved;
    int owned;
    unsigned baseline_next;
    unsigned control[2][JGR_HW_COUNTERS],control_us[2],control_valid,invalid;
} probe;
typedef char ProbeBudget[(sizeof probe+512u<GEOMETRY_PROBE_BYTES)?1:-1];

/* Small known workloads validate offsets and show the counter signature
   of register arithmetic versus uncached reads. They are not estimates of
   the whole city's cost. No geometry or worker-owned memory is modified. */
static void __attribute__((noinline)) arithmetic_control(void)
{
#ifdef __PSP__
    unsigned n=1024,bits=0x3f000000u;
    __asm__ volatile(
        "mtc1 %1,$f0\nmtc1 %1,$f2\nmtc1 %1,$f4\nmtc1 %1,$f6\nmtc1 %1,$f8\n"
        "1: add.s $f0,$f0,$f8\nadd.s $f2,$f2,$f8\n"
        "add.s $f4,$f4,$f8\nadd.s $f6,$f6,$f8\n"
        "addiu %0,%0,-1\nbnez %0,1b\nnop\n"
        : "+r"(n) : "r"(bits) : "$f0","$f2","$f4","$f6","$f8","memory");
#endif
}
static void __attribute__((noinline)) memory_control(void)
{
#ifdef __PSP__
    /* The location is read-only for this loop, already published. */
    const volatile unsigned *p=(void *)((uintptr_t)&probe.control_valid|0x40000000u);
    for(unsigned n=0;n<4096;n++)(void)*p;
#endif
}

static int stamp(JgrHwStamp *out)
{
    int result=crash_hw_counter(JGR_HW_STAMP,out);
    if(result<0 && !probe.frame[probe.count].error)probe.frame[probe.count].error=result;
    return result>=0;
}
void geometry_probe_request(void)
{
    if(probe.active || probe.requested || probe.ready)return;
    probe.count=0;probe.requested=1;probe.saved=0;
    probe.invalid=probe.control_valid=0;
    memset(probe.control,0,sizeof probe.control);memset(probe.control_us,0,sizeof probe.control_us);
    probe.baseline_next=1;
}
void geometry_probe_scene(unsigned frame,unsigned stage,int eligible,const float eye[3],const float clip[16])
{
    probe.scene.frame=frame;probe.scene.stage=eligible ? stage:~0u;
    memcpy(probe.scene.eye,eye,sizeof probe.scene.eye);
    memcpy(probe.scene.clip,clip,sizeof probe.scene.clip);
}
int geometry_probe_begin_frame(void)
{
    if(!probe.requested || probe.ready || probe.scene.stage==~0u)return 0;
    ProbeFrame *f=probe.frame+probe.count;*f=probe.scene;
    probe.scene.stage=~0u; /* only the next explicitly eligible game frame */
    fps_profile_break();
    /* ABBA, then BAAB: balance order and previous-frame cache history. */
    f->deferred=((probe.count&3u)==1u || (probe.count&3u)==2u) ^ (probe.count>=4);
    f->hash=2166136261u;
    f->cpu_mhz=scePowerGetCpuClockFrequencyInt();f->bus_mhz=scePowerGetBusClockFrequencyInt();
    MeProfile me;AudioMeProfile audio;me_profile_snapshot(&me);audio_me_profile_read(&audio);
    f->me=me.available;f->audio=audio.enabled;f->me_stops=me.stops;
    f->audio_timeouts=audio.timeouts;f->audio_fallbacks=audio.fallbacks;
    f->error=probe.baseline_next ? 0:crash_hw_counter(JGR_HW_CLAIM,NULL);
    probe.owned=!probe.baseline_next && f->error>=0;probe.active=1;probe.phase=CITY_INACTIVE;
    if(probe.owned) {
        /* Empty paired stamps calibrate syscall + counter-read overhead.
           Retain the minimum observed pair, do not silently subtract it. */
        f->calibration_us=~0u;
        for(unsigned i=0;i<16;i++) {
            JgrHwStamp a,b;if(!stamp(&a) || !stamp(&b))break;
            unsigned dt=b.time_us-a.time_us;
            if(dt<f->calibration_us && b.preempt_intr==a.preempt_intr && b.preempt_thread==a.preempt_thread) {
                f->calibration_us=dt;f->calibration_cpu=b.raw[1]-a.raw[1];
                f->calibration_memory=b.raw[3]-a.raw[3];
            }
        }
        if(!probe.count) {
            sceKernelDcacheWritebackRange(&probe,sizeof probe);
            for(unsigned k=0;k<2;k++) {
                JgrHwStamp a,b;if(!stamp(&a))break;
                if(k)memory_control();else arithmetic_control();
                if(!stamp(&b))break;
                probe.control_us[k]=b.time_us-a.time_us;
                for(unsigned j=0;j<JGR_HW_COUNTERS;j++)probe.control[k][j]=b.raw[j]-a.raw[j];
                if(b.preempt_intr==a.preempt_intr && b.preempt_thread==a.preempt_thread)probe.control_valid|=1u<<k;
            }
        }
    }
    return f->deferred;
}
void geometry_probe_phase(unsigned phase)
{
    if(!probe.active || !probe.owned || phase==probe.phase)return;
    JgrHwStamp now;
    if(!stamp(&now)){probe.phase=CITY_INACTIVE;return;}
    if(probe.phase<CITY_PHASE_COUNT) {
        ProbePhase *p=&probe.frame[probe.count].phase[probe.phase];
        unsigned dt=now.time_us-probe.last.time_us;
        unsigned ip=now.preempt_intr-probe.last.preempt_intr;
        unsigned tp=now.preempt_thread-probe.last.preempt_thread;
        p->us+=dt;p->segments++;p->interrupt_preempts+=ip;p->thread_preempts+=tp;
        if(ip || tp)p->interrupted++;else p->clean_us+=dt;
        for(unsigned i=0;i<JGR_HW_COUNTERS;i++) {
            unsigned delta=now.raw[i]-probe.last.raw[i];
            p->raw[i]+=delta;if(!ip && !tp)p->clean[i]+=delta;
        }
    }
    probe.last=now;probe.phase=phase;
}
void geometry_probe_batch(unsigned batch,unsigned mask)
{
    if(!probe.active)return;
    ProbeFrame *f=probe.frame+probe.count;
    f->hash=(f->hash^batch)*16777619u;f->hash=(f->hash^mask)*16777619u;f->batches++;
}
void geometry_probe_work(unsigned tested,unsigned classified,unsigned clipped,unsigned draws)
{
    if(!probe.active)return;
    ProbeFrame *f=probe.frame+probe.count;
    f->tested=tested;f->classified=classified;f->clipped=clipped;f->draws=draws;
}
void geometry_probe_timing(const CityTiming *timing)
{
    if(!probe.active)return;
    memcpy(probe.frame[probe.count].wall_us,timing->phase_us,sizeof timing->phase_us);
}
void geometry_probe_end_frame(int publication_error)
{
    if(!probe.active)return;
    geometry_probe_phase(CITY_INACTIVE);
    ProbeFrame *f=probe.frame+probe.count;
    if(publication_error<0)f->error=publication_error;
    if(!probe.baseline_next && (f->error<0 || !f->batches || !f->phase[CITY_GEOMETRY].segments))probe.invalid++;
    if(probe.owned)crash_hw_counter(JGR_HW_RELEASE,NULL);
    MeProfile me;AudioMeProfile audio;me_profile_snapshot(&me);audio_me_profile_read(&audio);
    f->health_ok=f->me && f->audio && me.available && audio.enabled &&
        me.stops==f->me_stops && audio.timeouts==f->audio_timeouts && audio.fallbacks==f->audio_fallbacks;
    fps_profile_break();
    probe.owned=probe.active=0;
    if(probe.baseline_next) {
        ProbeBaseline *b=probe.baseline+probe.count;
        b->frame=f->frame;b->stage=f->stage;b->health_ok=f->health_ok;b->hash=f->hash;b->tested=f->tested;b->classified=f->classified;b->clipped=f->clipped;b->draws=f->draws;
        memcpy(b->wall_us,f->wall_us,sizeof b->wall_us);memcpy(b->clip,f->clip,sizeof b->clip);
        probe.baseline_next=0;return;
    }
    probe.baseline_next=1;
    if(++probe.count==PROBE_FRAMES){probe.ready=1;probe.requested=0;}
}
int geometry_probe_ready(void){return probe.ready;}
static void dump_raw(FILE *out,const unsigned *raw)
{for(unsigned i=0;i<JGR_HW_COUNTERS;i++)fprintf(out,"%s%u",i ? ",":"",raw[i]);}
int geometry_probe_save(void)
{
    if(!probe.ready)return 0;
    char path[48];SceIoStat stat;unsigned slot;
    for(slot=1;slot<1000;slot++) {
        snprintf(path,sizeof path,"jgr_geometry_%03u.txt",slot);
        if(sceIoGetstat(path,&stat)<0)break;
    }
    FILE *out=slot<1000 ? fopen(path,"wb"):NULL;int ok=out!=NULL;
    if(out) {
        fprintf(out,"JGR_GEOMETRY version=2 build=%s frames=%u\n",crash_build_id(),probe.count);
        fprintf(out,"METHOD order=ABBA_BAAB A=live_GE B=GE_stalled_until_frame_built identical_renderer=1 identical_writebacks=1 simulation_continues=1 audio_ME_unchanged=1 global_counters=1 preempted_segments_also_reported_separately=1 io_after_measurement=1\n");
        fputs("OBSERVER each_sample_preceded_by_same_GE_mode_without_hardware_stamps=1 baseline_always_first=1 compare_only_matching_geometry=1\n",out);
        fprintf(out,"LIMITS memory_stalls_include_intrinsic_latency_and_contention=1 nonmemory_is_not_pure_arithmetic=1 IRQ_without_thread_switch_included=1 match_clip_bits_batch_hash_work_before_comparing=1 diagnostic_FPS_not_gameplay_FPS=1 stamp_overhead_unsubtracted=1 raw_layout_needs_counter_sanity_check=1\n");
        fprintf(out,"COUNTERS offsets=04,08,0c,10,14,18,1c,20,24,28,2c,30,34,38,3c,40,44,48,4c,50 names=system,cpu,stall_internal,stall_memory,stall_cop,stall_vfpu,sleep,bus,uncached_load,uncached_store,cached_load,cached_store,icache_miss,dcache_miss,dcache_writeback,cop0_inst,fpu_inst,vfpu_inst,local_bus,uninterpreted\n");
        for(unsigned k=0;k<2;k++) {
            fprintf(out,"CONTROL kind=%s expected_operations=4096 uninterrupted=%u us=%u raw=",k ? "uncached_load":"fpu_add",(probe.control_valid>>k)&1,probe.control_us[k]);
            dump_raw(out,probe.control[k]);fputc('\n',out);
        }
        for(unsigned i=0;i<probe.count;i++) {
            const ProbeFrame *f=probe.frame+i;
            fprintf(out,"FRAME sample=%u frame=%u stage=%u deferred=%u error=%d cpu_mhz=%d bus_mhz=%d hash=%08x batches=%u tested=%u classified=%u clipped=%u draws=%u me=%d audio=%d me_stops=%u audio_timeouts=%u audio_fallbacks=%u eye=%.9g,%.9g,%.9g calibration_us=%u calibration_cpu=%u calibration_memory=%u clip_bits=",
                i,f->frame,f->stage,f->deferred,f->error,f->cpu_mhz,f->bus_mhz,f->hash,f->batches,f->tested,f->classified,f->clipped,f->draws,f->me,f->audio,f->me_stops,f->audio_timeouts,f->audio_fallbacks,f->eye[0],f->eye[1],f->eye[2],f->calibration_us,f->calibration_cpu,f->calibration_memory);
            for(unsigned k=0;k<16;k++){unsigned bits;memcpy(&bits,f->clip+k,4);fprintf(out,"%s%08x",k ? ",":"",bits);}fputc('\n',out);
            const ProbeBaseline *b=probe.baseline+i;
            int match=b->stage==f->stage && b->health_ok && f->health_ok && b->hash==f->hash && b->tested==f->tested && b->classified==f->classified && b->clipped==f->clipped && b->draws==f->draws && !memcmp(b->clip,f->clip,sizeof b->clip);
            fprintf(out,"OBSERVER_SAMPLE sample=%u baseline_frame=%u matched=%d health_ok=%u baseline_us=",i,b->frame,match,f->health_ok);
            for(unsigned k=0;k<CITY_PHASE_COUNT;k++)fprintf(out,"%s%u",k ? ",":"",b->wall_us[k]);
            fputs(" instrumented_us=",out);
            for(unsigned k=0;k<CITY_PHASE_COUNT;k++)fprintf(out,"%s%u",k ? ",":"",f->wall_us[k]);
            fputc('\n',out);
            for(unsigned k=0;k<CITY_PHASE_COUNT;k++) {
                const ProbePhase *p=f->phase+k;
                fprintf(out,"PHASE sample=%u phase=%u us=%u clean_us=%u segments=%u interrupted=%u intr_preempts=%u thread_preempts=%u raw=",i,k,p->us,p->clean_us,p->segments,p->interrupted,p->interrupt_preempts,p->thread_preempts);
                dump_raw(out,p->raw);fputs(" clean=",out);dump_raw(out,p->clean);fputc('\n',out);
            }
        }
        fprintf(out,"END complete=1 invalid_frames=%u\n",probe.invalid);
        if(fflush(out) || ferror(out))ok=0;
        if(fclose(out))ok=0;
    }
    if(sceIoSync("ms0:",0)<0)ok=0;
    probe.slot=slot;probe.saved=ok ? 1:2;probe.ready=0;
    return ok;
}
void geometry_probe_status(char *out,unsigned bytes)
{
    if(probe.requested || probe.active)snprintf(out,bytes,"GEOMETRY %u/%u - HOLD VIEW",probe.count,PROBE_FRAMES);
    else if(probe.saved)snprintf(out,bytes,"GEOMETRY %03u %s",probe.slot,probe.saved!=1 ? "WRITE FAILED":probe.invalid ? "SAVED - COUNTER ERROR":"SAVED");
    else snprintf(out,bytes,"SELECT + TRIANGLE: GEOMETRY CAPTURE");
}
#endif
