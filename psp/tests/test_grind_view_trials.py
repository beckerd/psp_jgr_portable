"""Run and analyze the Triangle camera comparison, including deferred presentation."""
from pathlib import Path
import subprocess
import tempfile
import unittest

from psp.tests.test_grind_lod_trials import FLAGS
from psp.tests.test_savings_probe import ROOT, STUBS
from tools.analyze_savings_probe import analyze, VIEW_TRIAL_MODES

FIXTURE = r"""
#define JGR_GRIND_VIEW_TRIALS 1
static unsigned sky,online;
unsigned stage_late_sky_frames(void){return sky;}
#include "savings_probe.c"
int pedestrian_me_enabled(void){return online;}
void me_profile_snapshot(MeProfile *m){*m=(MeProfile){.available=online};}
void audio_me_profile_read(AudioMeProfile *a){*a=(AudioMeProfile){.enabled=online};}
int grind_work_pending(unsigned frame,GrindWork *w){(void)frame;memset(w,0,sizeof *w);return 1;}
const char *crash_build_id(void){return "view_trials_fixture";}
static FpsProfileScene scene={.zone=59};
static FpsProfileTotal sample={.frames=1,.elapsed_us=50000};
static float clip[16];
static void render(unsigned phase){
    assert(savings_probe_camera_frame()==phase);
    clip[0]=sinf(phase*.15f);
    savings_probe_scene(++scene.frame,6,1,clip);
    if(savings_probe_mode()==SAVINGS_GRIND_LATE_SKY){sky++;sample.elapsed_us=33333;}
    else sample.elapsed_us=50000;
    sample.cpu_us[0]=1000;
    assert(savings_probe_camera_frame()==(phase+1)%(SAVINGS_WARMUP+SAVINGS_SAMPLES));
    savings_probe_sample(&sample,&scene);
}
int main(void){
    assert(!mkdir("data",0700) && !mkdir("data/log",0700));
    savings_probe_button();assert(savings_probe_active() && !online);
    for(unsigned block=0;block<SAVINGS_BLOCKS;block++) {
        for(unsigned i=0;i<SAVINGS_WARMUP+SAVINGS_SAMPLES;i++)render(i);
        assert(probe.blocks[block].frames==24);
    }
    assert(!probe.error && savings_probe_ready() && savings_probe_save());
    assert(savings_probe_mode()==SAVINGS_NORMAL);
    float normal_fps=0,test_fps=0;const char *label=NULL;
    for(unsigned j=0;j<SAVINGS_VIEW_CANDIDATES;j++){
        assert(savings_probe_view_result(j,&normal_fps,&test_fps,&label) && label);
        assert(normal_fps==20.f);
        assert(j ? test_fps==20.f:fabsf(test_fps-30.f)<.001f);
    }
    assert(!savings_probe_view_result(SAVINGS_VIEW_CANDIDATES,&normal_fps,&test_fps,&label));
    savings_probe_button();
    for(unsigned i=0;i<SAVINGS_WARMUP+SAVINGS_SAMPLES;i++)render(i);
    clip[0]=.1f;savings_probe_scene(++scene.frame,6,1,clip);savings_probe_sample(&sample,&scene);
    assert(probe.error==2 && savings_probe_ready() && savings_probe_mode()==SAVINGS_NORMAL && savings_probe_save());
    savings_probe_button();render(0);online=1;
    for(unsigned i=1;i<SAVINGS_WARMUP+SAVINGS_SAMPLES;i++)render(i);
    assert(probe.error==3 && savings_probe_ready());
    return 0;
}
"""


class GrindViewTrialsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with tempfile.TemporaryDirectory() as work:
            work = Path(work)
            for name, contents in STUBS:
                (work/name).write_text('#pragma once\n'+contents)
            src = work/'fixture.c'
            src.write_text(FLAGS+FIXTURE)
            exe = work/'capture'
            subprocess.run(['cc', '-std=gnu99', '-O1', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-I'+str(work), '-I'+str(ROOT/'psp/src'), str(src), '-o', str(exe)], cwd=work, check=True)
            subprocess.run([exe], cwd=work, check=True)
            cls.capture = (work/'data/log/savings_001.txt').read_text()

    def test_bracketed_scene_and_exercised_modes(self):
        result = analyze(self.capture)
        self.assertEqual(result['media_engine']['available'], '0')
        self.assertEqual(result['view']['zone'], '59')
        self.assertEqual(result['baseline']['fps'], 20)
        self.assertEqual(dict(VIEW_TRIAL_MODES[1:]), {r['name']: r['kind'] for r in result['results']})
        late = next(r for r in result['results'] if r['name']=='sky_after_opaque_city')
        self.assertTrue(late['late_sky_exercised_in_both_repeats'])
        self.assertTrue(late['frame_repeatable_signal'])
        self.assertTrue(all(t['test']['late_sky_pct']==100 and t['test']['frames_within_34ms_pct']==100
                            for t in late['trials']))
        dormant = analyze(self.capture.replace('late_sky_frames=24','late_sky_frames=0'))
        self.assertFalse(dormant['results'][0]['late_sky_exercised_in_both_repeats'])
        self.assertFalse(dormant['results'][0]['frame_repeatable_signal'])

    def test_rejects_mismatched_phases_and_contaminated_controls(self):
        for before, after in [('phase_matrix_check=1','phase_matrix_check=0'), ('clip_drift=0','clip_drift=.002'),
                              ('eye_drift2=0','eye_drift2=.001'), ('late_sky_frames=0','late_sky_frames=24'),
                              ('group_placements=21,22,29','group_placements=1,2,3')]:
            with self.subTest(change=before), self.assertRaises(ValueError):
                analyze(self.capture.replace(before, after, 1))


if __name__=='__main__':
    unittest.main()
