from pathlib import Path
import unittest
from psp.tests import test_geometry_probe as helper
ROOT = helper.ROOT


class ScheduleTests(unittest.TestCase):
    compile_run = helper.GeometryProbeTests.compile_run

    def test_analysis_requires_complete_balanced_comparable_measurements(self):
        import importlib.util
        spec=importlib.util.spec_from_file_location('schedule_analysis',ROOT/'tools/analyze_ge_schedule.py')
        module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
        rows=['JGR_GE_SCHEDULE version=1 build=test stage=1']
        cpu=[0]*22;cpu[1]=420000;cpu[9]=360000;cpu[15]=120000
        player=[420000]+[0]*7;render=[0]*17;render[13]=300000
        vector=lambda x:','.join(map(str,x))
        for i,mode in enumerate(module.ORDER):
            rows.append(f'BLOCK index={i} mode={mode} frames=60 first={100+i*80} last={159+i*80} elapsed_us=3003000 ge_us=1800 vblank_us=660000 worst_us=50050 ticks=90 pedestrians=300 fallbacks=0 publications=400 gpu_start_busy=60 gpu_end_busy=20 gpu_start_stalled=0 gpu_end_stalled=0 gpu_missing=0 observer_us=1200 observer_max_us=30 eye_drift=0 forward_drift=0 eye=0,0,0 forward=0,1 clip_bits=same cpu_us={vector(cpu)} player_us={vector(player)} render_us={vector(render)} city_work=15000,11000,400000,100000,3000,140000,12000,5000')
        text='\n'.join(rows)+'\nEND complete=1 error=0 blocks=6\n'
        result=module.analyze(text)
        self.assertEqual(len(result['modes']),3)
        self.assertAlmostEqual(result['modes'][0]['averages']['city_ms'],8)
        self.assertAlmostEqual(result['modes'][0]['averages']['cpu_ms'],15)
        self.assertAlmostEqual(result['modes'][0]['averages']['fps'],19.98001998)
        for changed in (text.replace('complete=1','complete=0'),text.replace('frames=60','frames=59',1),
                        text.replace('eye_drift=0','eye_drift=6',1),text.replace('mode=0','mode=2',1),
                        text.replace('player_us=420000','player_us=450000',1)):
            with self.assertRaises(ValueError):module.analyze(changed)

    def test_fps_hook_uses_pending_frame_and_excludes_probe_from_play_totals(self):
        source=(ROOT/'psp/src/fps_profile.c').read_text()
        self.compile_run(r'''#define JGR_GE_SCHEDULE_PROBE 1
#define JGR_FPS_LOGGING 1
#define JGR_CITY_TIMING 1
#define JGR_DIAGNOSTICS 0
#include <assert.h>
''' + source + r'''
static unsigned probing,samples;
int ge_schedule_running(void){return probing;}
void ge_schedule_sample(const FpsProfileTotal *f,const FpsProfileScene *s,unsigned started){
    (void)started;assert(f->frames==1 && f->elapsed_us==50000 && f->ge_us==30 && f->vblank_us==11000);
    assert(s->frame==123 && f->cpu_us[LOGIC_PLAYER]==7000 && f->player_ticks==2);samples++;
}
static void submit(unsigned frame){
    fps_profile_frame_begin(100);fps_profile_phase(LOGIC_PLAYER,100);
    fps_profile_player_ticks(2);fps_profile_stop(7100);fps_profile_gameplay(1,1);
    FpsProfileScene s={.frame=frame};fps_profile_scene(&s,5,6000,1,0);fps_profile_submit();
}
int main(void){
    submit(1);fps_profile_present(50000,30,11000); /* initial boundary */
    submit(2);fps_profile_present(100000,30,11000);
    FpsProfileTotal total;fps_profile_total(1,&total);assert(total.frames==1);
    probing=1;submit(123);
    fps_profile_frame_begin(111111); /* next frame's logic is separate */
    fps_profile_gameplay(1,1);FpsProfileScene next={.frame=456};fps_profile_scene(&next,0,0,0,0);
    fps_profile_present(150000,30,11000);assert(samples==1);
    fps_profile_total(1,&total);assert(total.frames==1);
    probing=0;submit(3);fps_profile_present(200000,30,11000);
    fps_profile_total(1,&total);assert(total.frames==2);
}
''',[('pspkernel.h','static unsigned sceKernelGetSystemTimeLow(void){return 1;}')])

    def test_chunk_boundaries_and_reference_modes(self):
        source=(ROOT/'psp/src/ge_writeback.c').read_text()
        source=source.replace('#include <pspkernel.h>','').replace('#include "ge_list.h"','')
        self.compile_run(r'''#define JGR_TEST_GE_WRITEBACK 1
#define JGR_DIAGNOSTICS 0
#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
static unsigned list[128],visible[128],writes,calls;static void *last;
static struct {unsigned *start,*current;} state,*gu_list=&state;
static void sceKernelDcacheInvalidateRange(void *p,unsigned n){(void)p;(void)n;}
static void sceKernelDcacheWritebackAll(void){writes++;memcpy(visible,list,sizeof list);}
static void sceKernelDcacheWritebackRange(void *p,unsigned n){(void)p;(void)n;assert(!"generic publication must flush older allocations");}
int __real_sceGeListUpdateStallAddr(int id,void *p){assert(id==7);calls++;last=p;return 0;}
void *__real_sceGuGetMemory(int n){(void)n;return list;}
''' + source + r'''
int main(void){
    for(unsigned mode=0;mode<GE_CITY_MODES;mode++) {
        active=1;batch_depth=0;publication_id=-1;published_cursor=NULL;
        writes=calls=0;memset(list,0,sizeof list);memset(visible,0,sizeof visible);
        ge_writeback_city_mode(mode);gu_list->current=list+2;
        __wrap_sceGeListUpdateStallAddr(7,gu_list->current);
        ge_writeback_city_begin();unsigned before=writes;
        for(unsigned i=0;i<5;i++) {
            list[0]=100+i;list[2+i]=i+1;gu_list->current=list+3+i;
            __wrap_sceGeListUpdateStallAddr(7,gu_list->current);
            unsigned expected=before+(mode==GE_CITY_STREAMED ? i+1:mode==GE_CITY_CHUNKS ? (i+1)/2:0);
            assert(writes==expected && calls==expected);
            if(mode==GE_CITY_STREAMED || (mode==GE_CITY_CHUNKS && (i&1)))assert(visible[0]==100+i);
        }
        gu_list->current=list+20;list[19]=12345;ge_writeback_city_end();
        if(mode!=GE_CITY_STREAMED)assert(last==list+20 && visible[19]==12345 && visible[0]==104);
        ge_writeback_end();assert(!batch_depth && !city_batched);
    }
    active=1;ge_writeback_city_mode(GE_CITY_CHUNKS);gu_list->current=list+21;
    ge_writeback_city_begin();ge_writeback_batch_begin();unsigned before=writes;
    for(unsigned i=0;i<4;i++){gu_list->current++;__wrap_sceGeListUpdateStallAddr(7,gu_list->current);}
    assert(writes==before);ge_writeback_batch_end();assert(writes==before);
    ge_writeback_city_end();assert(writes==before+1 && last==gu_list->current);
}
''')

    def test_probe_balanced_samples_pairing_drift_cancel_and_restore(self):
        source=(ROOT/'psp/src/ge_schedule_probe.c').read_text()
        stubs=[('pspkernel.h','static unsigned now;static unsigned sceKernelGetSystemTimeLow(void){return ++now;}'),
               ('pspiofilemgr.h','typedef struct {int unused;} SceIoStat;static int sceIoGetstat(const char *p,SceIoStat *s){(void)p;(void)s;return -1;}static int sceIoSync(const char *p,int n){(void)p;(void)n;return 0;}'),
               ('pspge.h','enum {PSP_GE_LIST_COMPLETED,PSP_GE_LIST_QUEUED,PSP_GE_LIST_DRAWING_DONE,PSP_GE_LIST_STALL_REACHED};')]
        self.compile_run(r'''#define JGR_GE_SCHEDULE_PROBE 1
#define JGR_FPS_LOGGING 1
#define JGR_CITY_TIMING 1
#define JGR_TEST_GE_WRITEBACK 1
#define JGR_DIAGNOSTICS 0
#include <assert.h>
''' + source + r'''
static unsigned selected=GE_CITY_CHUNKS,writes;static int healthy=1;
void ge_writeback_city_mode(unsigned m){selected=m;}
void ge_writeback_totals(unsigned out[3]){out[0]=writes;out[1]=out[2]=0;}
void me_profile_snapshot(MeProfile *m){*m=(MeProfile){.available=healthy};}
void audio_me_profile_read(AudioMeProfile *a){*a=(AudioMeProfile){.enabled=1};}
const char *crash_build_id(void){return "test";}
int main(void){
    FpsProfileTotal f={.frames=1,.elapsed_us=50050,.ge_us=30,.vblank_us=11000,.worst_us=50050,.player_ticks=2,.ped_drawn=5,.city_profile_frames=1};
    f.cpu_us[LOGIC_PLAYER]=7000;f.cpu_us[FPS_CPU_DRAW+GFX_STAGE]=6000;
    float clip[16]={1};FpsProfileScene scene={.frame=1,.forward_z=1};
    ge_schedule_request();
    for(unsigned block=0;block<SCHEDULE_BLOCKS;block++) {
        for(unsigned i=0;i<SCHEDULE_WARMUP+SCHEDULE_SAMPLES;i++,scene.frame++) {
            ge_schedule_logic_begin();ge_schedule_scene(scene.frame,1,1,clip);
            assert(selected==order[block]);
            ge_schedule_player_gpu(0,PSP_GE_LIST_DRAWING_DONE);ge_schedule_player_gpu(1,PSP_GE_LIST_COMPLETED);
            writes+=5;ge_schedule_submit();
            ge_schedule_logic_begin(); /* next logic cannot replace pending observations */
            FpsProfileScene wrong=scene;wrong.frame++;ge_schedule_sample(&f,&wrong,now);
            assert(schedule.age==i);
            ge_schedule_sample(&f,&scene,now);
        }
    }
    assert(ge_schedule_ready() && !ge_schedule_running() && selected==GE_CITY_CHUNKS && !schedule.error);
    for(unsigned i=0;i<SCHEDULE_BLOCKS;i++) {
        const ScheduleBlock *b=schedule.block+i;
        assert(b->frames==60 && b->elapsed_us==3003000 && b->cpu_us[LOGIC_PLAYER]==420000);
        assert(b->publications==300 && b->gpu_start_busy==60 && !b->gpu_end_busy && !b->gpu_missing);
    }
    assert(ge_schedule_save());FILE *fp=fopen("jgr_schedule_001.txt","rb");assert(fp);fclose(fp);
    ge_schedule_request();
    for(unsigned i=0;i<22;i++,scene.frame++) {
        ge_schedule_scene(scene.frame,1,1,clip);ge_schedule_submit();
        if(i==21)scene.eye[0]=5;
        ge_schedule_sample(&f,&scene,now);
    }
    assert(ge_schedule_ready() && schedule.error==2 && selected==GE_CITY_CHUNKS);
    assert(ge_schedule_save());ge_schedule_request();ge_schedule_cancel();
    assert(ge_schedule_ready() && schedule.error==1 && selected==GE_CITY_CHUNKS);
    assert(ge_schedule_save());healthy=0;ge_schedule_request();ge_schedule_scene(++scene.frame,1,1,clip);
    assert(ge_schedule_ready() && schedule.error==3 && selected==GE_CITY_CHUNKS);
}
''',stubs)


if __name__=='__main__': unittest.main()
