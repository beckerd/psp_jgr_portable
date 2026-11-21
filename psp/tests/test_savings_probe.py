"""Live capture ordering, failure recovery, and submitted-frame ownership."""
from pathlib import Path
import unittest
import os
from psp.tests import test_geometry_probe as helper
ROOT = helper.ROOT

FLAGS = '''#define JGR_SAVINGS_PROBE 1
#define JGR_FPS_LOGGING 1
#define JGR_CITY_TIMING 1
#define JGR_DIAGNOSTICS 0
#include <assert.h>
'''
STUBS = [
    ('pspkernel.h', 'static unsigned now;static unsigned sceKernelGetSystemTimeLow(void){return ++now;}'),
    ('pspiofilemgr.h', 'static int sync_fail;static int sceIoSync(const char *p,int f){(void)p;(void)f;return sync_fail ? -1:0;}'),
]


class SavingsProbeTests(unittest.TestCase):
    compile_run = helper.GeometryProbeTests.compile_run

    @unittest.skipUnless(os.environ.get('JGR_TEST_ASSETS'), 'prepared assets required')
    def test_grind_actual_component_draw_preserves_animation_clocks(self):
        from psp.tests.test_render_batching import RenderBatchingTests
        RenderBatchingTests.fixture(self, 'grind_components', ['grind_signs.jgc','grind_signs.bin','grind_lifts.jgc'],
            sources=['psp/src/charpose.c','psp/src/ped_render_job.c'],
            defines=['-DJGR_SAVINGS_PROBE=1','-DJGR_GRIND_PROBE=1','-DJGR_FPS_LOGGING=1','-DJGR_DIAGNOSTICS=0'])

    def test_grind_sequence_coarse_timing_and_component_restore(self):
        source = (ROOT/'psp/src/savings_probe.c').read_text()
        flags = FLAGS.replace('#define JGR_CITY_TIMING 1', '#define JGR_CITY_TIMING 0\n#define JGR_GRIND_PROBE 1')
        self.compile_run(flags + source + r'''
int pedestrian_me_enabled(void){return 1;}
void me_profile_snapshot(MeProfile *m){*m=(MeProfile){.available=1};}
void audio_me_profile_read(AudioMeProfile *a){*a=(AudioMeProfile){.enabled=1};}
const char *crash_build_id(void){return "grind_fixture";}
int main(void){
    assert(SAVINGS_BLOCKS==57 && SAVINGS_TEST_MODES==15);
    assert(!mkdir("data",0700));assert(!mkdir("data/log",0700));
    float clip[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    FpsProfileScene scene={.zone=12};FpsProfileTotal f={.frames=1,.elapsed_us=50000,.player_ticks=2};
    f.cpu_us[LOGIC_PLAYER]=8000;f.grind_sign_triangles=300;
    f.geometry_triangles[FPS_GEOMETRY_LIGHTS]=52;
    const unsigned expected[]={SAVINGS_NORMAL,SAVINGS_NO_GRIND_SIGNS,SAVINGS_HOLD_GRIND_SIGNS,
        SAVINGS_NO_GRIND_LIFTS,SAVINGS_NO_GRIND_LIGHTS,SAVINGS_NO_TRAFFIC,SAVINGS_NO_CITY_DRAW,
        SAVINGS_NO_SHADOWS,SAVINGS_NO_ACTORS,SAVINGS_NO_PEDS,SAVINGS_NO_SKY,SAVINGS_NO_ARROWS,
        SAVINGS_NO_TAGS,SAVINGS_NO_EFFECTS,SAVINGS_NO_PICKUPS};
    unsigned seen[SAVINGS_MODES]={0};savings_probe_button();
    for(unsigned block=0;block<SAVINGS_BLOCKS;block++){
        unsigned index=index_at(block),mode=expected[index];assert(mode_at(block)==mode);seen[mode]++;
        for(unsigned i=0;i<SAVINGS_WARMUP+SAVINGS_SAMPLES;i++){
            savings_probe_scene(++scene.frame,6,1,clip);
            assert(savings_probe_mode()==mode && savings_probe_owns_frame(scene.frame));
            assert(savings_probe_fps()==(i<=SAVINGS_WARMUP ? 0.f:20.f));
            assert(savings_probe_hide(mode));
            assert(savings_probe_city_distance(1200)==1200 && savings_probe_lod2(25600)==25600);
            FpsProfileScene wrong=scene;wrong.frame++;unsigned age=probe.age;
            savings_probe_sample(&f,&wrong);assert(probe.age==age);
            savings_probe_sample(&f,&scene);age=probe.age;
            savings_probe_sample(&f,&scene);assert(probe.age==age);
        }
        assert(probe.blocks[block].sign_triangles==300*SAVINGS_SAMPLES);
        assert(probe.blocks[block].geometry[FPS_GEOMETRY_LIGHTS]==52*SAVINGS_SAMPLES);
        assert(!probe.blocks[block].city_frames && !probe.blocks[block].city_reads);
    }
    for(unsigned i=1;i<SAVINGS_TEST_MODES;i++)assert(seen[expected[i]]==2);
    assert(!seen[SAVINGS_CITY800] && !probe.error && savings_probe_mode()==SAVINGS_NORMAL);
    assert(savings_probe_fps()==0.f);
    assert(savings_probe_save());FILE *out=fopen("data/log/savings_001.txt","rb");assert(out);
    char line[4096];assert(fgets(line,sizeof line,out));
    assert(strstr(line,"version=2") && strstr(line,"stage=6 profile=grind_components"));
    unsigned modes=0,blocks=0;while(fgets(line,sizeof line,out)){
        modes+=!strncmp(line,"MODE ",5);blocks+=!strncmp(line,"BLOCK ",6);
    }
    fclose(out);assert(modes==15 && blocks==57);
    savings_probe_button();savings_probe_scene(++scene.frame,6,1,clip);probe.at=1;
    assert(savings_probe_hide(SAVINGS_NO_GRIND_SIGNS));savings_probe_cancel(1);
    for(unsigned i=1;i<SAVINGS_MODES;i++)assert(!savings_probe_hide(i));
    assert(savings_probe_save());savings_probe_button();savings_probe_scene(++scene.frame,2,1,clip);
    assert(probe.error==4 && !savings_probe_active());
}
''', STUBS)

    def test_grind_analysis_current_props_geometry_and_catchup(self):
        from tools.analyze_savings_probe import analyze
        rows = ['JGR_SAVINGS version=2 build=fixture stage=6 profile=grind_components',
                'METHOD blocks=57 samples=24',
                'LAYOUT cpu=22 player=8 player_detail=9 render=25 props=12 city_work=14']
        rows += [f'MODE id={i} name=mode_{i} kind={"baseline" if i==0 else "ceiling"}' for i in range(15)]
        vector = lambda v: ','.join(map(str, v))
        for i in range(57):
            mode = 0 if i%2==0 else i//2+1 if i//2<14 else 28-i//2
            # Lower visual cost also lowers catch-up ticks: CPU saved must
            # remain separate from player cost normalized per tick.
            ticks = 48 if mode==0 else 24
            cpu = [0]*22;cpu[1]=4000*ticks;cpu[10]=480000 if mode==0 else 240000
            props=[0]*12;props[9:12]=[12000,48000,cpu[10]-60000]
            rows.append(f'BLOCK index={i} mode={mode} frames=24 elapsed_us=1200000 ge_us=24000 vblank_us=240000 ticks={ticks} peds=96 fallbacks=0 city_triangles=240000 observer_us=240 eye_drift2=0 clip_drift=0 '
                        f'cpu_us={vector(cpu)} player_us={vector([cpu[1]]+[0]*7)} player_detail_us={vector([0]*9)} '
                        f'render_us={vector([0]*25)} props_us={vector(props)} city_work={vector([0]*14)} '
                        f'geometry=2400,4800,9600,0,240,480,1200 sign_triangles=7200 house_frames=3 city_frames=0 city_clock_reads=0 '
                        f'cpu_samples_us={vector([sum(cpu)//24]*24)} elapsed_samples_us={vector([50000]*24)}')
        text='\n'.join(rows)+'\nEND complete=1 error=0 completed_blocks=57\n'
        report=analyze(text);b=report['baseline'];self.assertEqual(report['profile'],'grind_components')
        self.assertEqual((b['signs_ms'],b['lifts_ms'],b['light_strips_ms']),(17.5,2,.5))
        self.assertEqual(b['sign_triangles'],300);self.assertEqual(b['lift_triangles'],30)
        for r in report['results']:
            self.assertEqual(r['cpu_saved_ms'],14)
            self.assertEqual(r['trials'][0]['saved']['player_ms_per_tick'],0)
        for broken in (text.replace('stage=6','stage=2'),text.replace('city_frames=0','city_frames=24',1),
                       text.replace('geometry=2400,','geometry=',1),text.replace('props=12','props=9')):
            with self.assertRaises(ValueError):analyze(broken)

    def test_actual_city_selection_and_retained_lists_restore(self):
        from psp.tests.test_render_batching import RenderBatchingTests
        RenderBatchingTests.fixture(self, 'stage_savings', [], defines=[
            '-DJGR_SAVINGS_PROBE=1', '-DJGR_FPS_LOGGING=1',
            '-DJGR_CITY_TIMING=1', '-DJGR_DIAGNOSTICS=0'])

    def test_view_diagnostic_city_filters_restore_the_held_view(self):
        from psp.tests.test_render_batching import RenderBatchingTests
        RenderBatchingTests.fixture(self, 'stage_savings', [], defines=[
            '-DJGR_VIEW_DIAGNOSTIC=1', '-DJGR_DIAGNOSTICS=0', '-DJGR_FPS_LOGGING=0'])

    def test_analysis_pairs_repeats_and_rejects_bad_evidence(self):
        from tools.analyze_savings_probe import analyze
        rows = ['JGR_SAVINGS version=1 build=fixture stage=2',
                'METHOD blocks=65 samples=24',
                'LAYOUT cpu=22 player=8 player_detail=9 render=25 props=9 city_work=14']
        rows += [f'MODE id={i} name=mode_{i} kind={"baseline" if i==0 else "candidate" if i<=6 else "ceiling"}' for i in range(17)]
        vector = lambda values: ','.join(map(str, values))
        for i in range(65):
            mode = 0 if i%2==0 else i//2+1 if i//2<16 else 32-i//2
            cpu = [0]*22
            cpu[1], cpu[9], cpu[10], cpu[12], cpu[15] = 240000, 240000, 120000, 48000, 240000 if mode==0 else 120000
            rows.append(f'BLOCK index={i} mode={mode} frames=24 elapsed_us=1200000 ge_us=24000 vblank_us=240000 ticks=36 peds=96 fallbacks=0 city_triangles=240000 observer_us=240 eye_drift2=0 clip_drift=0 '
                        f'cpu_us={vector(cpu)} player_us={vector([240000]+[0]*7)} player_detail_us={vector([0]*9)} '
                        f'render_us={vector([0]*25)} props_us={vector([120000]+[0]*8)} city_work={vector([0]*14)} '
                        f'cpu_samples_us={vector([sum(cpu)//24]*24)} elapsed_samples_us={vector([50000]*24)}')
        text = '\n'.join(rows)+'\nEND complete=1 error=0 completed_blocks=65\n'
        result = analyze(text)
        self.assertEqual(result['baseline']['fps'], 20)
        self.assertEqual(result['baseline']['cpu_ms'], 37)
        self.assertEqual(len(result['results']), 16)
        for row in result['results']:
            self.assertEqual(row['cpu_saved_ms'], 5)
            self.assertTrue(row['repeatable_signal'])
        for broken in (text.replace('complete=1', 'complete=0'),
                       text.replace('frames=24', 'frames=23', 1),
                       text.replace('eye_drift2=0', 'eye_drift2=nan', 1),
                       text.replace('mode=1 ', 'mode=2 ', 1),
                       text.replace('elapsed_us=1200000', 'elapsed_us=1', 1)):
            with self.assertRaises(ValueError):
                analyze(broken)
        noisy = analyze(text.replace('fallbacks=0', 'fallbacks=1'))
        self.assertTrue(all(not r['repeatable_signal'] for r in noisy['results']))

    def test_sequence_restoration_health_drift_and_atomic_save(self):
        source = (ROOT/'psp/src/savings_probe.c').read_text()
        self.compile_run(FLAGS + source + r'''
static unsigned healthy=1,stops;
int pedestrian_me_enabled(void){return healthy;}
void me_profile_snapshot(MeProfile *m){*m=(MeProfile){.available=healthy,.stops=stops};}
void audio_me_profile_read(AudioMeProfile *a){*a=(AudioMeProfile){.enabled=1};}
const char *crash_build_id(void){return "host_fixture";}
static float clip[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,1,0};
static FpsProfileScene scene={.frame=1,.zone=12,.forward_z=1};
static FpsProfileTotal sample={.frames=1,.elapsed_us=50000,.ge_us=1000,
    .vblank_us=10000,.city_profile_frames=1,.player_ticks=2};
static void frame(void){
    savings_probe_scene(++scene.frame,2,1,clip);
    FpsProfileScene wrong=scene;wrong.frame++;
    unsigned age=probe.age;savings_probe_sample(&sample,&wrong);assert(probe.age==age);
    savings_probe_sample(&sample,&scene);
    age=probe.age;savings_probe_sample(&sample,&scene);assert(probe.age==age);
}
int main(void){
    assert(!mkdir("data",0700));assert(!mkdir("data/log",0700));
    sample.cpu_us[LOGIC_PLAYER]=12000;sample.cpu_us[FPS_CPU_DRAW+GFX_STAGE]=6000;
    savings_probe_button();unsigned appearances[SAVINGS_MODES]={0};
    for(unsigned block=0;block<SAVINGS_BLOCKS;block++) {
        unsigned mode=mode_at(block);appearances[mode]++;
        if(block&1)assert(mode_at(block-1)==0 && mode_at(block+1)==0);
        assert(mode==mode_at(SAVINGS_BLOCKS-1-block));
        for(unsigned i=0;i<SAVINGS_WARMUP+SAVINGS_SAMPLES;i++) {
            frame();
            if(probe.age && !(block==SAVINGS_BLOCKS-1 && !savings_probe_active()))assert(savings_probe_mode()==mode);
        }
    }
    assert(!savings_probe_active() && savings_probe_ready() && !probe.error);
    assert(savings_probe_mode()==0 && savings_probe_city_distance(1200)==1200);
    for(unsigned i=1;i<SAVINGS_TEST_MODES;i++)assert(appearances[i]==2);
    for(unsigned i=0;i<SAVINGS_BLOCKS;i++) {
        assert(probe.blocks[i].frames==SAVINGS_SAMPLES);
        assert(probe.blocks[i].elapsed==SAVINGS_SAMPLES*50000);
        assert(cpu_ms(probe.blocks+i)==18.);
    }
    assert(savings_probe_save());
    FILE *file=fopen("data/log/savings_001.txt","rb");assert(file);
    char line[4096];unsigned blocks=0,end=0,pairs=0;
    while(fgets(line,sizeof line,file)) {
        blocks+=!strncmp(line,"BLOCK ",6);pairs+=!strncmp(line,"PAIR ",5);
        end+=!strncmp(line,"END complete=1 error=0",22);
    }
    fclose(file);assert(blocks==SAVINGS_BLOCKS && pairs==2*(SAVINGS_TEST_MODES-1) && end==1);
    assert(access("data/log/savings_001.txt.tmp",F_OK));
    /* A cancelled variant immediately restores policy and saves partial rows. */
    savings_probe_button();frame();probe.at=2*SAVINGS_COMBINED-1;
    assert(savings_probe_city_distance(1200)==800 && savings_probe_lod2(25600)==6400);
    savings_probe_button();assert(probe.error==1 && savings_probe_mode()==0);
    assert(savings_probe_save());
    /* View movement during warmup is rejected too. */
    savings_probe_button();frame();scene.eye[0]=5;frame();
    assert(probe.error==2 && !savings_probe_active());assert(savings_probe_save());scene.eye[0]=0;
    savings_probe_button();frame();clip[1]=.03f;frame();
    assert(probe.error==2);assert(savings_probe_save());clip[1]=0;
    savings_probe_button();frame();scene.zone++;frame();
    assert(probe.error==2);assert(savings_probe_save());
    /* A failed write retains samples, retries separately, never overwrites. */
    savings_probe_button();frame();savings_probe_cancel(1);sync_fail=1;
    assert(!savings_probe_save() && probe.saved==2);
    unsigned retained=probe.stage;savings_probe_button();assert(probe.ready && probe.stage==retained);
    sync_fail=0;assert(savings_probe_save());
    healthy=0;savings_probe_button();frame();assert(probe.error==3);assert(savings_probe_save());healthy=1;
    savings_probe_button();frame();stops++;
    while(savings_probe_active())frame();
    assert(probe.error==3 && savings_probe_mode()==0);assert(savings_probe_save());
    savings_probe_button();savings_probe_scene(++scene.frame,1,1,clip);
    assert(probe.error==4 && savings_probe_mode()==0);assert(savings_probe_save());
    savings_probe_button();sample.city_profile_frames=0;frame();
    assert(probe.error==5 && savings_probe_mode()==0);
}
''', STUBS)

    def test_fps_pending_frame_and_cancel_excluded_from_normal_totals(self):
        source = (ROOT/'psp/src/fps_profile.c').read_text()
        self.compile_run(FLAGS + source + r'''
static unsigned owned,samples;
int savings_probe_active(void){return owned!=0;}
int savings_probe_owns_frame(unsigned frame){return frame==owned;}
void savings_probe_sample(const FpsProfileTotal *f,const FpsProfileScene *s){
    assert(s->frame==123 && f->frames==1 && f->elapsed_us==50000);
    assert(f->cpu_us[LOGIC_PLAYER]==7000 && f->player_ticks==2);samples++;
}
static void submit(unsigned frame){
    fps_profile_frame_begin(100);fps_profile_phase(LOGIC_PLAYER,100);
    fps_profile_player_ticks(2);fps_profile_stop(7100);fps_profile_gameplay(2,1);
    FpsProfileScene s={.frame=frame};fps_profile_scene(&s,5,6000,1,0);fps_profile_submit();
}
int main(void){
    submit(1);fps_profile_present(50000,30,11000);
    submit(2);fps_profile_present(100000,30,11000);
    FpsProfileTotal total;fps_profile_total(2,&total);assert(total.frames==1);
    submit(123);owned=123;
    fps_profile_frame_begin(111111);fps_profile_gameplay(2,1);
    FpsProfileScene next={.frame=456};fps_profile_scene(&next,0,0,0,0);
    fps_profile_present(150000,30,11000);assert(samples==1);
    fps_profile_total(2,&total);assert(total.frames==1);
    owned=0;submit(3);fps_profile_present(200000,30,11000);
    fps_profile_total(2,&total);assert(total.frames==2);
}
''', STUBS)

    def test_disabled_build_keeps_normal_policies(self):
        self.compile_run('''#include "savings_probe.h"
#include <assert.h>
int main(void){
 assert(!savings_probe_active() && !savings_probe_hide(SAVINGS_NO_BUILDINGS));
 assert(savings_probe_city_distance(1200)==1200 && savings_probe_lod2(25600)==25600);
 for(unsigned i=0;i<11;i++)assert(savings_probe_city_record(i));
}
''')
