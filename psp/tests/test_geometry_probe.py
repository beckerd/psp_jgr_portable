"""The live probe has no renderer forks; validate accounting and publication."""
from pathlib import Path
import subprocess
import tempfile
import unittest
ROOT = Path(__file__).resolve().parents[2]
class GeometryProbeTests(unittest.TestCase):
    def compile_run(self, code, includes=()):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            for name, text in includes:
                (tmp/name).write_text(text)
            (tmp/'main.c').write_text(code)
            command=['cc','-O1','-g','-std=gnu99','-fsanitize=address,undefined',
                '-fno-sanitize-recover=all','-I'+str(tmp),'-I'+str(ROOT/'psp/src'),
                str(tmp/'main.c'),'-o',str(tmp/'test')]
            r=subprocess.run(command,capture_output=True,text=True)
            self.assertEqual(r.returncode,0,r.stdout+r.stderr)
            r=subprocess.run([str(tmp/'test')],cwd=tmp,capture_output=True,text=True)
            self.assertEqual(r.returncode,0,r.stdout+r.stderr)
    def test_kernel_counter_ownership_and_restore(self):
        source=(ROOT/'psp/tools/crashprx/profile.inc').read_text()
        source=source.replace('#include <pspintrman_kernel.h>','').replace('#include <pspsdk.h>','')
        source=source.replace('(volatile unsigned *)0xbc400000u','registers')
        source=source.replace('*(volatile unsigned *)0xbc000030u','access_mode')
        source=source.replace('__asm__ volatile("sync" ::: "memory")','((void)0)')
        self.compile_run(r'''#include <assert.h>
#include <string.h>
#include "crash_shared.h"
static unsigned registers[21],access_mode;
static JgrCrashShared memory,*shared=&memory;
static unsigned thread=5,stamp_time=50,k1=0x1234;
static unsigned pspSdkSetK1(unsigned value){unsigned old=k1;k1=value;return old;}
typedef struct {unsigned size,intrPreemptCount,threadPreemptCount;} SceKernelThreadRunStatus;
static unsigned sceKernelCpuSuspendIntr(void){return 0;}
static void sceKernelCpuResumeIntr(unsigned k){(void)k;}
static unsigned sceKernelGetThreadId(void){return thread;}
static unsigned sceKernelGetSystemTimeLow(void){return stamp_time;}
static int sceKernelReferThreadRunStatus(int id,SceKernelThreadRunStatus *s){assert(id==5);s->intrPreemptCount=4;s->threadPreemptCount=7;return 0;}
''' + source + r'''
int main(void){
    unsigned original[21];for(unsigned i=1;i<21;i++)registers[i]=100+i;
    memcpy(original,registers,sizeof original);
    assert(jgr_geometry_counter(JGR_HW_CLAIM)<0);
    shared->hw.requested=1;shared->main_thread=5;
    access_mode=0x100;assert(jgr_geometry_counter(JGR_HW_CLAIM)==-3);
    access_mode=0;registers[0]=1;assert(jgr_geometry_counter(JGR_HW_CLAIM)==-4);registers[0]=0;
    assert(!jgr_geometry_counter(JGR_HW_CLAIM));assert(registers[0]==1);
    for(unsigned i=1;i<21;i++){assert(registers[i]==0);registers[i]=1000+i;}
    assert(!jgr_geometry_counter(JGR_HW_STAMP));
    assert(shared->hw.stamp.raw[19]==1020 && shared->hw.stamp.preempt_intr==4);
    assert(jgr_geometry_counter(JGR_HW_CLAIM)==-2);
    thread=6;assert(jgr_geometry_counter(JGR_HW_RELEASE)<0 && registers[0]==1);thread=5;
    assert(!jgr_geometry_counter(JGR_HW_RELEASE));assert(!memcmp(original,registers,sizeof original));
    assert(jgr_geometry_counter(JGR_HW_STAMP)==-5);
    assert(!jgr_geometry_counter(JGR_HW_RELEASE));assert(k1==0x1234);
}
''')
    def test_deferred_ge_preserves_flush_and_syscall_count(self):
        source=(ROOT/'psp/src/ge_writeback.c').read_text()
        source=source.replace('#include <pspkernel.h>','')
        source=source.replace('#include "ge_list.h"','')
        self.compile_run(r'''#define JGR_TEST_GE_WRITEBACK 1
#define JGR_GEOMETRY_PROBE 1
#define JGR_CITY_TIMING 1
#define JGR_FPS_LOGGING 1
#define JGR_DIAGNOSTICS 0
#include <assert.h>
#include <stdint.h>
#include <stddef.h>
static unsigned writes,calls;static void *last;static unsigned list[64];
static struct {unsigned *start,*current;} state,*gu_list=&state;
static void sceKernelDcacheInvalidateRange(void *p,unsigned n){(void)p;(void)n;}
static void sceKernelDcacheWritebackAll(void){writes++;}
static void sceKernelDcacheWritebackRange(void *p,unsigned n){(void)p;(void)n;assert(!"generic publication must flush older allocations");}
int __real_sceGeListUpdateStallAddr(int id,void *p){assert(id==7);calls++;last=p;return 0;}
void *__real_sceGuGetMemory(int n){(void)n;return list;}
''' + source + r'''
int main(void){
    /* Alias switching is not needed to exercise publication on the host. */
    active=1;
    ge_writeback_defer(1,list);
    for(unsigned i=1;i<10;i++){assert(!__wrap_sceGeListUpdateStallAddr(7,list+i));assert(last==list);}
    assert(writes==9 && calls==9);
    assert(!ge_writeback_release() && last==list+9 && calls==10 && writes==9);
    assert(!ge_writeback_release() && calls==10);
    ge_writeback_defer(0,list);assert(!__wrap_sceGeListUpdateStallAddr(7,list+10));
    assert(last==list+10 && writes==10 && calls==11);
    ge_writeback_defer(1,list);assert(ge_writeback_release()<0);
}
''')
    def test_city_publication_flushes_final_data_and_releases_tail(self):
        source=(ROOT/'psp/src/ge_writeback.c').read_text()
        source=source.replace('#include <pspkernel.h>','').replace('#include "ge_list.h"','')
        self.compile_run(r'''#define JGR_TEST_GE_WRITEBACK 1
#define JGR_GEOMETRY_PROBE 0
#define JGR_DIAGNOSTICS 0
#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
static unsigned writes,calls,list[128],visible[128];
static void *last;static int fail;
static struct {unsigned *start,*current;} state,*gu_list=&state;
static void sceKernelDcacheInvalidateRange(void *p,unsigned n){(void)p;(void)n;}
static void sceKernelDcacheWritebackAll(void){writes++;memcpy(visible,list,sizeof list);}
static void sceKernelDcacheWritebackRange(void *p,unsigned n){(void)p;(void)n;assert(!"generic publication must flush older allocations");}
int __real_sceGeListUpdateStallAddr(int id,void *p){assert(id==7);calls++;last=p;return fail ? -1:0;}
int __wrap_sceGeListUpdateStallAddr(int,void *);
void *__real_sceGuGetMemory(int n){
    unsigned *p=gu_list->current;gu_list->current+=n/4;
    __wrap_sceGeListUpdateStallAddr(7,gu_list->current);return p;
}
''' + source + r'''
int main(void){
    /* Host pointers do not use PSP aliases: enter the live-list state. */
    active=1;gu_list->current=list+4;
    assert(!__wrap_sceGeListUpdateStallAddr(7,gu_list->current));
    unsigned *older=__wrap_sceGuGetMemory(8);older[0]=123;
    assert(writes==1 && calls==1); /* allocations never publish early */
    gu_list->current=list+8;ge_writeback_batch_begin();
    assert(last==list+8 && writes==2 && calls==2 && visible[4]==123);
    ge_writeback_batch_begin();
    older[0]=456; /* a range starting at the previous cursor would miss this */
    for(unsigned i=9;i<64;i++){
        list[i]=i*3;gu_list->current=list+i+1;
        __wrap_sceGeListUpdateStallAddr(7,gu_list->current);
    }
    assert(writes==2 && calls==2 && visible[4]==123 && last==list+8);
    ge_writeback_batch_end();assert(writes==2 && calls==2); /* nested */
    list[64]=999;gu_list->current=list+65; /* direct command tail, no SDK kick */
    ge_writeback_batch_end();
    assert(writes==3 && calls==3 && last==list+65);
    assert(visible[4]==456 && visible[64]==999);
    ge_writeback_batch_begin();ge_writeback_batch_end();ge_writeback_batch_end();
    assert(writes==3 && calls==3); /* empty and unmatched end are harmless */
    /* A failed publication remains retryable at the next boundary. */
    fail=1;gu_list->current=list+66;ge_writeback_batch_begin();
    fail=0;ge_writeback_batch_end();assert(last==list+66 && calls==5);
    ge_writeback_batch_begin();gu_list->current=list+67;
    __wrap_sceGeListUpdateStallAddr(7,gu_list->current);ge_writeback_end();
    assert(last==list+67 && calls==6 && !active && !batch_depth);
    ge_writeback_batch_begin();ge_writeback_batch_end();assert(calls==6);
    __wrap_sceGeListUpdateStallAddr(7,list+68);
    assert(calls==7 && writes==6); /* SDK work outside a live list unchanged */
    /* Fresh list with no preceding draw obtains its id inside the batch. */
    active=1;publication_id=-1;published_cursor=NULL;gu_list->current=list;
    ge_writeback_batch_begin();assert(calls==7);
    gu_list->current=list+10;__wrap_sceGeListUpdateStallAddr(7,gu_list->current);
    ge_writeback_batch_end();assert(last==list+10 && calls==8 && writes==7);
}
''')
    def test_probe_rollover_preemption_pairing_and_save(self):
        source=(ROOT/'psp/src/geometry_probe.c').read_text()
        stubs=[('pspkernel.h','static void sceKernelDcacheWritebackRange(const void *p,unsigned n){(void)p;(void)n;}'),
            ('pspiofilemgr.h','typedef struct {int unused;} SceIoStat; static int sceIoGetstat(const char *p,SceIoStat *s){(void)p;(void)s;return -1;} static int sceIoSync(const char *p,int n){(void)p;(void)n;return 0;}'),
            ('psppower.h','static int scePowerGetCpuClockFrequencyInt(void){return 333;} static int scePowerGetBusClockFrequencyInt(void){return 166;}')]
        self.compile_run(r'''#define JGR_GEOMETRY_PROBE 1
#define JGR_CITY_TIMING 1
#define JGR_FPS_LOGGING 1
#define JGR_DIAGNOSTICS 0
#include <assert.h>
''' + source + r'''
static JgrHwStamp fake;
static int claimed,fail_claim;
const char *crash_build_id(void){return "test";}
void fps_profile_break(void){}
void me_profile_snapshot(MeProfile *m){*m=(MeProfile){.available=1};}
void audio_me_profile_read(AudioMeProfile *a){*a=(AudioMeProfile){.enabled=1};}
int crash_hw_counter(unsigned command,JgrHwStamp *out){
    if(command==JGR_HW_CLAIM){assert(!claimed);if(fail_claim)return -100;claimed=1;return 0;}
    if(command==JGR_HW_RELEASE){claimed=0;return 0;}
    assert(claimed);fake.time_us+=5;
    for(unsigned i=0;i<JGR_HW_COUNTERS;i++)fake.raw[i]+=i+10;
    *out=fake;return 0;
}
int main(void){
    float eye[3]={0},clip[16]={0};
    geometry_probe_request();
    for(unsigned n=0;n<PROBE_FRAMES*2;n++){
        geometry_probe_scene(n,1,1,eye,clip);
        int idle=geometry_probe_begin_frame();
        assert(idle==((n/2%4==1 || n/2%4==2) ^ (n/2>=4)));
        geometry_probe_batch(42,3);geometry_probe_work(100,200,3,4);
        CityTiming timing={0};timing.phase_us[CITY_GEOMETRY]=100;
        geometry_probe_timing(&timing);
        fake.time_us=0xfffffffdu;for(unsigned i=0;i<JGR_HW_COUNTERS;i++)fake.raw[i]=0xfffffffdu;
        geometry_probe_phase(CITY_GEOMETRY);
        geometry_probe_phase(CITY_INDICES);
        fake.preempt_intr++;geometry_probe_phase(CITY_SUBMISSION);
        geometry_probe_phase(CITY_INACTIVE);
        geometry_probe_end_frame(0);
        assert(!claimed);
    }
    assert(geometry_probe_ready() && probe.count==PROBE_FRAMES);
    for(unsigned i=0;i<PROBE_FRAMES;i++){
        ProbePhase *p=probe.frame[i].phase;
        assert(p[CITY_GEOMETRY].raw[0]==10 && p[CITY_GEOMETRY].clean[0]==10 && p[CITY_GEOMETRY].us==5);
        assert(p[CITY_INDICES].raw[0]==10 && !p[CITY_INDICES].clean[0] && p[CITY_INDICES].interrupted==1);
    }
    assert(geometry_probe_save() && !geometry_probe_ready());
    fail_claim=1;geometry_probe_request();
    for(unsigned n=0;n<PROBE_FRAMES*2;n++){
        geometry_probe_scene(n,1,1,eye,clip);geometry_probe_begin_frame();
        geometry_probe_phase(CITY_GEOMETRY);geometry_probe_end_frame(0);
    }
    assert(probe.invalid==PROBE_FRAMES && !claimed);
    assert(geometry_probe_save());
    char status[128];geometry_probe_status(status,sizeof status);assert(strstr(status,"COUNTER ERROR"));
}
''',stubs)
    def test_analysis_rejects_changed_views_bad_controls_and_incomplete_files(self):
        import importlib.util
        spec=importlib.util.spec_from_file_location('analyze_geometry',ROOT/'tools/analyze_geometry_probe.py')
        module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
        rows=[]
        for kind,index in [('fpu_add',16),('uncached_load',8)]:
            raw=[0]*20;raw[index]=4096
            rows.append(f"CONTROL kind={kind} uninterrupted=1 raw="+','.join(map(str,raw)))
        for i in range(2):
            raw=[0]*20;raw[1]=333000;raw[3]=166500
            encoded=','.join(map(str,raw))
            rows.append(f"FRAME sample={i} stage=1 deferred={i} error=0 cpu_mhz=333 bus_mhz=166 hash=abc batches=10 tested=100 classified=100 clipped=3 draws=10 me=1 audio=1 me_stops=0 audio_timeouts=0 audio_fallbacks=0 clip_bits=identical")
            rows.append(f"PHASE sample={i} phase=6 us=1000 clean_us=1000 segments=10 interrupted=0 raw={encoded} clean={encoded}")
            rows.append(f"OBSERVER_SAMPLE sample={i} matched=1 health_ok=1 baseline_us=0,0,0,0,0,0,900,0,0,0 instrumented_us=0,0,0,0,0,0,1000,0,0,0")
        text='\n'.join(rows)+'\nEND complete=1\n'
        result=module.analyze(text)
        self.assertTrue(result['counter_signatures_valid'])
        self.assertEqual(len(result['matched_groups']),1)
        self.assertEqual(result['samples'][0]['memory_stall_ms'],.5)
        self.assertEqual(result['samples'][0]['observer_geometry_ms'],.1)
        self.assertFalse(module.analyze(text.replace('clip_bits=identical','clip_bits=changed',1))['matched_groups'])
        self.assertFalse(module.analyze(text.replace('uninterrupted=1','uninterrupted=0'))['matched_groups'])
        self.assertEqual(len(module.analyze(text.replace('uninterrupted=1','uninterrupted=0'))['baseline_groups']),1)
        self.assertFalse(module.analyze(text.replace('END complete=1',''))['matched_groups'])
        # First real PSP capture: interrupted controls cannot validate a
        # precise benchmark. A clean FPU signature in a same-device/build
        # companion capture can corroborate the SDK register layout only.
        fpu='12780,12780,219,1927,5,0,0,1804,51,23,199,167,5,0,0,30,4106,0,0,0'
        memory='250944,250944,3132,210457,60,0,0,196570,4208,122,3060,1873,269,95,53,413,63,0,0,0'
        real='JGR_GEOMETRY version=1 build=test\nCONTROL kind=fpu_add uninterrupted=1 raw='+fpu+'\nCONTROL kind=uncached_load uninterrupted=0 raw='+memory+'\n'
        evidence=module.control_evidence(real)
        self.assertTrue(evidence['layout_supported'])
        self.assertFalse(evidence['both_controls_uninterrupted'])
        interrupted=real.replace('kind=fpu_add uninterrupted=1','kind=fpu_add uninterrupted=0')
        self.assertFalse(module.analyze(interrupted)['counter_signatures_valid'])
        self.assertTrue(module.analyze(interrupted,real)['control_reference_used'])
        self.assertFalse(module.analyze(interrupted,real.replace('build=test','build=different'))['counter_signatures_valid'])

if __name__=='__main__': unittest.main()
