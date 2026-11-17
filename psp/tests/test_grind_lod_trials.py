"""Short authored-LOD trials retain native rendering outside explicit tests."""
from pathlib import Path
import subprocess
import tempfile
import unittest

from psp.tests import test_geometry_probe as geometry
from psp.tests.test_grind_focus import FOCUS
from psp.tests.test_savings_probe import STUBS
from tools.analyze_savings_probe import analyze, LOD_TRIAL_MODES

ROOT = Path(__file__).resolve().parents[2]
FLAGS = FOCUS + '#define JGR_GRIND_LOD_TRIALS 1\n'
FIXTURE = r'''
#include "savings_probe.c"
static int healthy=1;
int pedestrian_me_enabled(void){return healthy;}
void me_profile_snapshot(MeProfile *m){*m=(MeProfile){.available=1};}
void audio_me_profile_read(AudioMeProfile *a){*a=(AudioMeProfile){.enabled=1};}
const char *crash_build_id(void){return "lod_trials_fixture";}
int grind_work_pending(unsigned frame,GrindWork *w){(void)frame;memset(w,0,sizeof *w);w->work[0]=2;return 1;}
static void ordinary(void)
{
    assert(savings_probe_mode()==SAVINGS_NORMAL && savings_probe_world_quarters()==4);
    assert(savings_probe_sign_lod2(90000)==90000 && savings_probe_city_lod2(160000)==160000);
    assert(savings_probe_lod2(90000)==90000 && savings_probe_city_distance(1200)==1200);
    assert(savings_probe_city_mip_bias(0.f)==0.f);
    assert(!savings_probe_hide(SAVINGS_NO_GRIND_SIGNS));
    assert(savings_probe_city_draw(0,0) && savings_probe_city_draw(1,1));
}
int main(void)
{
    assert(SAVINGS_TEST_MODES==7 && SAVINGS_BLOCKS==25);
    assert(!mkdir("data",0700) && !mkdir("data/log",0700));
    unsigned expected[]={SAVINGS_NORMAL,SAVINGS_SIGN_LOD50,SAVINGS_CITY_LOD50,
        SAVINGS_SIGN_CITY_LOD50,SAVINGS_CITY_MIP_BIAS,SAVINGS_NO_GRIND_SIGNS,SAVINGS_CITY_NO_FAR};
    unsigned seen[7]={0};float clip[16]={0};FpsProfileScene scene={.zone=3};
    FpsProfileTotal f={.frames=1,.elapsed_us=50000,.player_ticks=1};
    char status[128];savings_probe_status(status,sizeof status);assert(strstr(status,"25 BLOCKS"));
    float normal=-1,early=-1;assert(!savings_probe_lod_result(SAVINGS_SIGN_CITY_LOD50,&normal,&early));
    ordinary();savings_probe_button();
    for(unsigned block=0;block<SAVINGS_BLOCKS;block++) {
        unsigned index=index_at(block),mode=expected[index];assert(mode_at(block)==mode);seen[index]++;
        int sign=mode==SAVINGS_SIGN_LOD50 || mode==SAVINGS_SIGN_CITY_LOD50;
        int city=mode==SAVINGS_CITY_LOD50 || mode==SAVINGS_SIGN_CITY_LOD50;
        for(unsigned i=0;i<SAVINGS_WARMUP+SAVINGS_SAMPLES;i++) {
            savings_probe_scene(++scene.frame,6,1,clip);assert(savings_probe_mode()==mode);
            assert(savings_probe_world_quarters()==4 && savings_probe_city_distance(1200)==1200);
            assert(savings_probe_sign_lod2(90000)==(sign?22500:90000));
            assert(savings_probe_city_lod2(160000)==(city?40000:160000));
            assert(savings_probe_city_mip_bias(0.f)==(mode==SAVINGS_CITY_MIP_BIAS?1.f:0.f));
            assert(savings_probe_city_mip_bias(.5f)==(mode==SAVINGS_CITY_MIP_BIAS?1.5f:.5f));
            assert(savings_probe_lod2(90000)==90000); /* Unrelated placed scenery. */
            assert(savings_probe_hide(SAVINGS_NO_GRIND_SIGNS)==(mode==SAVINGS_NO_GRIND_SIGNS));
            for(int far=0;far<2;far++)for(int pass=0;pass<2;pass++)
                assert(savings_probe_city_draw(far,pass)==!(far && mode==SAVINGS_CITY_NO_FAR));
            f.cpu_us[1]=1000;f.cpu_us[9]=city?18000:20000;f.cpu_us[10]=sign?8000:10000;
            f.prop_us[FPS_PROP_GRIND_SIGNS]=f.cpu_us[10];
            f.elapsed_us=mode==SAVINGS_SIGN_CITY_LOD50?33333:city?40000:50000;
            f.grind_sign_triangles=sign?50:mode==SAVINGS_NO_GRIND_SIGNS?0:100;
            f.geometry_triangles[FPS_GEOMETRY_CITY_NEAR]=city?200:400;
            f.geometry_triangles[FPS_GEOMETRY_CITY_FAR]=mode==SAVINGS_CITY_NO_FAR?0:city?300:200;
            unsigned age=probe.age;FpsProfileScene wrong=scene;wrong.frame++;
            savings_probe_sample(&f,&wrong);assert(probe.age==age);
            savings_probe_sample(&f,&scene);age=probe.age;
            savings_probe_sample(&f,&scene);assert(probe.age==age);
        }
        assert(probe.blocks[block].frames==24 && probe.blocks[block].focus.work[0]==48);
    }
    assert(seen[0]==13);for(unsigned i=1;i<7;i++)assert(seen[i]==2);
    assert(!probe.error && savings_probe_ready());ordinary();assert(!savings_probe_lod_result(SAVINGS_SIGN_CITY_LOD50,&normal,&early));
    sync_fail=1;assert(!savings_probe_save());
    assert(!savings_probe_lod_result(SAVINGS_SIGN_CITY_LOD50,&normal,&early));
    assert(!savings_probe_lod_result(SAVINGS_CITY_MIP_BIAS,&normal,&early));
    savings_probe_button();assert(savings_probe_ready());sync_fail=0;
    assert(savings_probe_save());assert(savings_probe_lod_result(SAVINGS_SIGN_CITY_LOD50,&normal,&early));
    assert(normal==20.f && fabsf(early-30.0003f)<.0001f);
    assert(!savings_probe_lod_result(SAVINGS_SIGN_CITY_LOD50,NULL,&early));
    savings_probe_status(status,sizeof status);assert(strstr(status,"TEST 002 SAVED"));
    assert(savings_probe_lod_result(SAVINGS_CITY_MIP_BIAS,&normal,&early) && normal==20.f && early==20.f);
    assert(!savings_probe_lod_result(SAVINGS_NORMAL,&normal,&early));
    assert(!savings_probe_lod_result(SAVINGS_NO_GRIND_SIGNS,&normal,&early));
    assert(!savings_probe_lod_result(~0u,&normal,&early));
    /* Different local brackets must not borrow the global/combined mean,
       and unequal trials combine elapsed intervals, not arithmetic FPS. */
    probe.blocks[8].elapsed=24*30000;probe.blocks[16].elapsed=24*90000;
    probe.blocks[7].elapsed=24*40000;probe.blocks[17].elapsed=24*60000;
    assert(savings_probe_lod_result(SAVINGS_CITY_MIP_BIAS,&normal,&early));
    assert(fabsf(normal-1000000.f/55000.f)<.0001f && early==20.f);
    assert(savings_probe_lod_result(SAVINGS_SIGN_CITY_LOD50,&normal,&early));
    assert(normal==20.f && fabsf(early-30.0003f)<.0001f);
    /* Every cancellation path returns both authored thresholds immediately. */
    for(unsigned reason=1;reason<=5;reason++) {
        savings_probe_button();assert(!savings_probe_lod_result(SAVINGS_SIGN_CITY_LOD50,&normal,&early));
        savings_probe_scene(++scene.frame,6,1,clip);savings_probe_sample(&f,&scene);
        probe.at=5;probe.age=0;savings_probe_scene(++scene.frame,6,1,clip);
        assert(savings_probe_mode()==SAVINGS_SIGN_CITY_LOD50);
        if(reason==1)savings_probe_button();
        else if(reason==2){scene.eye[0]=5;savings_probe_sample(&f,&scene);scene.eye[0]=0;}
        else if(reason==3){healthy=0;probe.age=SAVINGS_WARMUP;probe.blocks[5].frames=SAVINGS_SAMPLES-1;savings_probe_sample(&f,&scene);healthy=1;}
        else if(reason==4)savings_probe_scene(++scene.frame,2,1,clip);
        else {f.frames=2;savings_probe_sample(&f,&scene);f.frames=1;}
        assert(probe.error==reason);ordinary();assert(savings_probe_save());
        assert(!savings_probe_lod_result(SAVINGS_SIGN_CITY_LOD50,&normal,&early));
    }
    return 0;
}
'''


class GrindLodTrialsTests(unittest.TestCase):
    compile_run = geometry.GeometryProbeTests.compile_run

    @classmethod
    def setUpClass(cls):
        with tempfile.TemporaryDirectory(prefix='jgr-grind-lod-') as folder:
            folder=Path(folder)
            for name, text in STUBS:
                (folder/name).write_text('#pragma once\n'+text)
            source=folder/'fixture.c';source.write_text(FLAGS+FIXTURE)
            command=['cc','-O1','-g','-std=gnu99','-fsanitize=address,undefined',
                     '-fno-sanitize-recover=all','-I'+str(folder),'-I'+str(ROOT/'psp/src'),
                     str(source),'-o',str(folder/'fixture')]
            build=subprocess.run(command,capture_output=True,text=True)
            if build.returncode:
                raise AssertionError(build.stdout+build.stderr)
            run=subprocess.run([str(folder/'fixture')],cwd=folder,capture_output=True,text=True)
            if run.returncode:
                raise AssertionError(run.stdout+run.stderr)
            cls.capture=(folder/'data/log/savings_002.txt').read_text()

    def test_actual_sequence_output_and_independent_signals(self):
        report=analyze(self.capture)
        self.assertEqual(report['profile'],'grind_lod_trials')
        self.assertEqual(report['baseline']['fps'],20)
        rows={row['name']:row for row in report['results']}
        self.assertEqual({name:row['kind'] for name,row in rows.items()},dict(LOD_TRIAL_MODES[1:]))
        sign=rows['sign_authored_LOD_50pct'];city=rows['city_authored_LOD_50pct']
        self.assertTrue(sign['repeatable_signal']);self.assertFalse(sign['frame_repeatable_signal'])
        self.assertEqual(sign['cpu_saved_ms'],2);self.assertEqual(sign['elapsed_saved_ms'],0)
        self.assertTrue(city['frame_repeatable_signal']);self.assertEqual(city['elapsed_saved_ms'],10)
        self.assertAlmostEqual(rows['sign_city_authored_LOD_50pct']['elapsed_saved_ms'],16.667)
        self.assertIn('diagnostic ceilings',report['limits'])
        self.assertIn('appearance must be reviewed',report['limits'])

    def test_analysis_rejects_changed_policy_mislabeled_ceiling_and_bad_capture(self):
        for broken in (
            self.capture.replace('kind=ceiling','kind=candidate',1),
            self.capture.replace('world_resolution_quarters=4','world_resolution_quarters=2'),
            self.capture.replace('candidate_requires_renderable_far=1','candidate_requires_renderable_far=0'),
            self.capture.replace('empty_far_models_may_disappear=0','empty_far_models_may_disappear=1'),
            self.capture.replace('generic_scenery_LOD_unchanged=1','generic_scenery_LOD_unchanged=0'),
            self.capture.replace('mip_bias_preserves_geometry=1','mip_bias_preserves_geometry=0'),
            self.capture.replace('mip_bias_offset=1','mip_bias_offset=2'),
            self.capture.replace('ME_scheduler_unchanged=1','ME_scheduler_unchanged=0'),
            self.capture.replace('warmup=12','warmup=0'),
            self.capture.replace('version=4','version=3'),
            self.capture.replace('stage=6','stage=2'),
            self.capture.replace('complete=1','complete=0'),
            self.capture.replace('eye_drift2=0','eye_drift2=nan',1),
            self.capture.replace('mode=1 ','mode=2 ',1),
            self.capture.replace('city_frames=0','city_frames=24',1),
        ):
            with self.assertRaises(ValueError):
                analyze(broken)

    def test_disabled_and_legacy_helpers_remain_unchanged(self):
        self.compile_run('#define JGR_DIAGNOSTICS 0\n#include <assert.h>\n#include "savings_probe.h"\n'+r'''
int main(void){assert(!JGR_GRIND_LOD_TRIALS && !savings_probe_active());
assert(savings_probe_world_quarters()==4 && savings_probe_city_distance(1200)==1200);
assert(savings_probe_sign_lod2(90000)==90000 && savings_probe_city_lod2(160000)==160000);}
''')
        self.compile_run(FOCUS+r'''
#include "savings_probe.h"
static unsigned mode;
unsigned savings_probe_mode(void){return mode;}
int main(void){
mode=SAVINGS_LOD50;assert(savings_probe_city_lod2(160000)==40000);
assert(savings_probe_sign_lod2(90000)==90000);
mode=SAVINGS_LOD75;assert(savings_probe_city_lod2(160000)==90000);
mode=SAVINGS_COMBINED;assert(savings_probe_city_lod2(160000)==40000);
mode=SAVINGS_SIGN_CITY_LOD50;assert(savings_probe_city_lod2(160000)==160000);
assert(savings_probe_sign_lod2(90000)==90000);
mode=SAVINGS_CITY_MIP_BIAS;assert(savings_probe_city_mip_bias(.5f)==.5f);}
''')

    def test_invalid_feature_combinations_do_not_compile(self):
        with tempfile.TemporaryDirectory(prefix='jgr-grind-lod-flags-') as folder:
            folder=Path(folder);source=folder/'flags.c'
            for flags in (FLAGS+'#define JGR_GRIND_HOTSPOTS 1\n',
                          FLAGS.replace('#define JGR_GRIND_FOCUS 1','#define JGR_GRIND_FOCUS 0'),
                          FLAGS.replace('#define JGR_GRIND_PROBE 1','#define JGR_GRIND_PROBE 0')):
                source.write_text(flags+'#include "savings_probe.h"\n')
                result=subprocess.run(['cc','-fsyntax-only','-I'+str(ROOT/'psp/src'),str(source)],capture_output=True,text=True)
                self.assertNotEqual(result.returncode,0)
                self.assertIn('GRIND_LOD_TRIALS requires',result.stderr)


if __name__=='__main__':
    unittest.main()
