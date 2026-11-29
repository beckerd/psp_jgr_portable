"""Run and analyze the Triangle camera comparison, including deferred presentation."""
from pathlib import Path
import subprocess
import tempfile
import unittest
import re

from psp.tests.test_grind_lod_trials import FLAGS
from psp.tests.test_savings_probe import ROOT, STUBS
from tools.analyze_savings_probe import analyze, ME_TRIAL_MODES, VIEW_TRIAL_MODES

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


def compile_capture(fixture):
    with tempfile.TemporaryDirectory() as work:
        work = Path(work)
        for name, contents in STUBS:
            (work/name).write_text('#pragma once\n'+contents)
        src = work/'fixture.c'
        src.write_text(FLAGS+fixture)
        exe = work/'capture'
        subprocess.run(['cc', '-std=gnu99', '-O1', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I'+str(work), '-I'+str(ROOT/'psp/src'), str(src), '-o', str(exe)], cwd=work, check=True)
        subprocess.run([exe], cwd=work, check=True)
        return (work/'data/log/savings_001.txt').read_text()


class GrindViewTrialsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.capture = compile_capture(FIXTURE)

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


class GrindMeTrialsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        source = r'''
#define JGR_GRIND_VIEW_TRIALS 1
#define JGR_GRIND_ME_TRIALS 1
#include "savings_probe.c"
static unsigned counters[GRIND_RENDER_COUNTERS];
unsigned stage_late_sky_frames(void){return 0;}
int pedestrian_me_enabled(void){return 1;}
void me_profile_snapshot(MeProfile *m){*m=(MeProfile){.available=1};}
void audio_me_profile_read(AudioMeProfile *a){*a=(AudioMeProfile){.enabled=1};}
const char *crash_build_id(void){return "me_trial_fixture";}
void chars_grind_me_profile(unsigned out[GRIND_RENDER_COUNTERS]){memcpy(out,counters,sizeof counters);}
int grind_work_pending(unsigned f,GrindWork *w){(void)f;memset(w,0,sizeof *w);return 1;}
int main(void){
    assert(!mkdir("data",0700) && !mkdir("data/log",0700));
    FpsProfileScene scene={.zone=10};FpsProfileTotal sample={.frames=1};
    float clip[16]={0};
    savings_probe_button();
    for(unsigned block=0;block<SAVINGS_BLOCKS;block++){
        for(unsigned i=0;i<SAVINGS_WARMUP+SAVINGS_SAMPLES;i++){
            clip[0]=sinf(i*.15f);savings_probe_scene(++scene.frame,6,1,clip);
            unsigned mode=savings_probe_mode();
            int full=mode==SAVINGS_NORMAL || mode==SAVINGS_GRIND_ME_EVERY_FRAME;
            int signs=full || mode==SAVINGS_GRIND_ME_SIGNS_ONLY;
            int lifts=full || mode==SAVINGS_GRIND_ME_LIFTS_ONLY;
            int lights=full || mode==SAVINGS_GRIND_ME_LIGHTS_ONLY;
            int every=savings_probe_grind_me_every_frame();
            assert(every==(!JGR_GRIND_ME_CADENCE_TRIALS || mode!=SAVINGS_NORMAL));
            sample.cpu_us[0]=mode==SAVINGS_NORMAL ? 28000:34000;
            sample.elapsed_us=mode==SAVINGS_NORMAL ? 33333:50000;
            counters[GRIND_RENDER_MEMORY]=200000;
            unsigned sign_job=signs && (every || i%3==0);
            unsigned lift_job=lifts,light_job=lights && (every || i%4==0);
            unsigned jobs=sign_job+lift_job+light_job;
            counters[GRIND_RENDER_QUEUED_SIGNS]+=sign_job;
            counters[GRIND_RENDER_QUEUED_LIFTS]+=lift_job;
            counters[GRIND_RENDER_QUEUED_LIGHTS]+=light_job;
            if(jobs){
                counters[GRIND_RENDER_QUEUED]+=jobs;counters[GRIND_RENDER_READY]+=jobs;
                counters[GRIND_RENDER_LATE_PASSES]++;counters[GRIND_RENDER_CHUNKS]+=20;
                counters[GRIND_RENDER_TICKS]+=500;counters[GRIND_RENDER_MAX_TICKS]=40;
            }
            if(signs){counters[GRIND_RENDER_USED_SIGNS]+=5;counters[GRIND_RENDER_HELD_SIGNS]++;}
            else counters[GRIND_RENDER_CPU_SIGNS]+=5;
            if(lifts){
                counters[GRIND_RENDER_USED_LIFTS]+=2;
                counters[GRIND_RENDER_COMPARABLE_LIFT_DRAWS]++;
                if(!every && i%6==0)counters[GRIND_RENDER_REPEATED_LIFT_DRAWS]++;
            }else counters[GRIND_RENDER_CPU_LIFTS]+=2;
            if(lights)counters[GRIND_RENDER_USED_LIGHTS]+=3;else counters[GRIND_RENDER_CPU_LIGHTS]+=3;
            savings_probe_sample(&sample,&scene);
        }
    }
    assert(!probe.error && savings_probe_ready() && savings_probe_save());
    assert(savings_probe_grind_me_every_frame()==!JGR_GRIND_ME_CADENCE_TRIALS);
    return 0;
}
'''
        cls.capture = compile_capture(source)
        cls.cadence = compile_capture('#define JGR_GRIND_ME_CADENCE_TRIALS 1\n'+source)

    def test_cadence_compares_all_families_and_returns_to_mixed_schedule(self):
        result = analyze(self.cadence)
        self.assertEqual(result['profile'], 'grind_me_mixed_cadence')
        self.assertEqual(result['baseline']['renderer_queued_per_frame'], 38/24)
        continuity = result['lift_packet_continuity']
        self.assertEqual(continuity['mixed']['comparable_draws'], 72)
        self.assertEqual(continuity['mixed']['repeated_draws'], 12)
        self.assertAlmostEqual(continuity['mixed']['repeat_percent'], 100/6)
        self.assertEqual(continuity['every_frame'], {'comparable_draws': 48, 'repeated_draws': 0, 'repeat_percent': 0.})
        row, = result['results']
        self.assertEqual(row['name'], 'ME_every_frame')
        self.assertTrue(row['mixed_cadence_repeatable_frame_gain'])
        self.assertTrue(row['mixed_cadence_repeatable_cpu_gain'])
        self.assertAlmostEqual(row['mixed_cadence_frame_saved_ms'], 16.667)
        for t in row['trials']:
            self.assertEqual(t['visible_ME_families'], ['sign', 'lift', 'light'])
            self.assertEqual(t['test']['renderer_queued_per_frame'], 3)
            for k, period in [('sign', 3), ('lift', 1), ('light', 4)]:
                key = f'renderer_queued_{k}_jobs_per_frame'
                self.assertEqual(t['baseline'][key], 1/period)
                self.assertEqual(t['test'][key], 1)

    def test_cadence_requires_hardware_and_actual_reduced_work(self):
        legend = re.search(r'renderer_counters=(\S+)', self.cadence)[1].split(',')
        for key, value in [('queued_sign_jobs', '24'), ('queued_lift_jobs', '8'), ('queued_light_jobs', '8'),
                           ('ready', '0'), ('declined_placements', '5'), ('cold_light_views', '5'), ('used_lift_passes', '0')]:
            def change(match):
                counters = match[2].split(',')
                if key.startswith('queued_'):
                    total = legend.index('queued')
                    counters[total] = str(int(counters[total]) + int(value) - int(counters[legend.index(key)]))
                if key == 'used_lift_passes':
                    counters[legend.index('repeated_lift_draws')] = counters[legend.index('comparable_lift_draws')] = '0'
                counters[legend.index(key)] = value
                return match[1]+','.join(counters)
            with self.subTest(key=key):
                capture = re.sub(r'(BLOCK [^\n]*? mode=0 [^\n]*?grind_render=)([0-9,]+)', change, self.cadence)
                row = analyze(capture)['results'][0]
                self.assertFalse(row['mixed_cadence_repeatable_frame_gain'])
                if key.startswith('queued_'):
                    self.assertFalse(row['ME_comparison_exercised_in_both_repeats'])
                if key == 'cold_light_views':
                    self.assertTrue(row['ME_comparison_exercised_in_both_repeats'])
                    self.assertFalse(row['trials'][0]['complete_geometry'])
        offline = self.cadence.replace('HEALTH available=1', 'HEALTH available=0')
        self.assertFalse(analyze(offline)['results'][0]['mixed_cadence_repeatable_cpu_gain'])

    def test_mixed_capture_rejects_mislabeled_schedule_and_packet_totals(self):
        for old, new in [('sign_frames=3', 'sign_frames=1'), ('retained_xy_scale=1.45', 'retained_xy_scale=nan'),
                         ('grind_render=200000,38,', 'grind_render=200000,24,')]:
            with self.subTest(field=old), self.assertRaises(ValueError):
                analyze(self.cadence.replace(old, new, 1))

    def test_lift_packet_continuity_for_nonconsecutive_draws(self):
        legend = re.search(r'renderer_counters=(\S+)', self.cadence)[1].split(',')
        for repeated in (0, 1):
            def no_consecutive_draws(match):
                values = match[1].split(',')
                values[legend.index('comparable_lift_draws')] = '0'
                values[legend.index('repeated_lift_draws')] = str(repeated)
                return 'grind_render='+','.join(values)
            capture = re.sub(r'grind_render=([0-9,]+)', no_consecutive_draws, self.cadence)
            if repeated:
                with self.assertRaisesRegex(ValueError, 'consecutive elevator'):
                    analyze(capture)
            else:
                rates = analyze(capture)['lift_packet_continuity']
                self.assertTrue(all(counts['repeat_percent'] is None for counts in rates.values()))

    def test_legacy_three_frame_capture_without_per_family_counts(self):
        legacy = self.cadence.replace('grind_me_mixed_cadence', 'grind_me_cadence')
        legacy = legacy.replace('ME_lift1_sign3_light4', 'ME_every_3_frames')
        legacy = re.sub(r'^ME_CADENCE .*\n', '', legacy, flags=re.MULTILINE)
        legend = re.search(r'renderer_counters=(\S+)', legacy)[1].split(',')
        keep = [i for i, name in enumerate(legend) if not name.startswith('queued_') and not name.endswith('_lift_draws')]
        legacy = legacy.replace(','.join(legend), ','.join(legend[i] for i in keep))
        def joint_packet_totals(match):
            values = match[3].split(',')
            values[legend.index('queued')] = values[legend.index('ready')] = '16' if match[2] == '0' else '48'
            return match[1] + ','.join(values[i] for i in keep)
        legacy = re.sub(r'(BLOCK [^\n]*? mode=(\d+) [^\n]*?grind_render=)([0-9,]+)', joint_packet_totals, legacy)
        result = analyze(legacy)
        self.assertEqual(result['profile'], 'grind_me_cadence')
        self.assertTrue(result['results'][0]['every_3_frames_repeatable_frame_gain'])

    def test_actual_me_passes_fallbacks_and_deadlines(self):
        result = analyze(self.capture)
        self.assertEqual(result['view']['zone'], '10')
        self.assertEqual(set(ME_TRIAL_MODES[1:]), {(v['name'], v['kind']) for v in result['results']})
        base = result['baseline']
        self.assertEqual(base['renderer_used_sign_passes_per_frame'], 5)
        self.assertEqual(base['renderer_cpu_lift_passes_per_frame'], 0)
        self.assertEqual(base['renderer_held_sign_passes_per_frame'], 1)
        self.assertEqual(base['renderer_used_light_groups_per_frame'], 3)
        self.assertEqual(base['renderer_late_passes_per_frame'], 1)
        self.assertEqual(base['renderer_chunks_per_frame'], 20)
        self.assertEqual(base['renderer_ticks_per_frame'], 500)
        self.assertEqual(base['renderer_lifetime_max_chunk_ticks'], 40)
        for row in result['results']:
            self.assertTrue(row['ME_comparison_exercised_in_both_repeats'])
            self.assertEqual(row['trials'][0]['test']['fps'], 20.)
            self.assertLess(row['elapsed_saved_ms'], 0.)
            self.assertTrue(row['full_ME_repeatable_cpu_gain'])
            self.assertTrue(row['full_ME_repeatable_frame_gain'])

    def test_no_hardware_and_empty_placements_cannot_claim_a_win(self):
        legend = re.search(r'renderer_counters=(\S+)', self.capture)[1].split(',')
        cpu_draws = {'cpu_sign_passes': 5, 'cpu_lift_passes': 2, 'cpu_light_groups': 3}
        offline = [str(24*cpu_draws.get(name, 0)) for name in legend]
        no_hardware = re.sub(r'grind_render=[0-9,]+', 'grind_render='+','.join(offline),
                             self.capture.replace('HEALTH available=1', 'HEALTH available=0'))
        self.assertEqual(analyze(no_hardware)['baseline']['renderer_cpu_sign_passes_per_frame'], 5)
        for capture in (self.capture.replace('HEALTH available=1', 'HEALTH available=0'),
                        no_hardware,
                        re.sub(r'grind_render=[0-9,]+', 'grind_render='+','.join(['0']*len(legend)), self.capture)):
            for row in analyze(capture)['results']:
                self.assertFalse(row['ME_comparison_exercised_in_both_repeats'])
                self.assertFalse(row['frame_repeatable_signal'])
                self.assertFalse(row['repeatable_signal'])
                self.assertFalse(row['full_ME_repeatable_frame_gain'])

    def test_rejects_camera_or_me_control_changes(self):
        for before, after in [('reuse=0','reuse=1'), ('unchanged_visibility=1','unchanged_visibility=0'),
                              ('clip_drift=0','clip_drift=.002'), ('ME_scheduler_unchanged=1','ME_scheduler_unchanged=0'),
                              ('declined_placements,reuse_hits','reuse_hits,reuse_hits'),
                              ('grind_render=200000,0,0,0,0,0','grind_render=200000,0,0,0,0,1')]:
            with self.subTest(change=before), self.assertRaises(ValueError):
                analyze(self.capture.replace(before, after, 1))

    def test_all_retained_signs_do_not_exercise_fresh_sign_work(self):
        legend = re.search(r'renderer_counters=(\S+)', self.capture)[1].split(',')
        def hold_signs(match):
            counters = match[2].split(',')
            counters[legend.index('held_sign_passes')] = counters[legend.index('used_sign_passes')]
            return match[1]+','.join(counters)
        capture = re.sub(r'(BLOCK [^\n]*? mode=2 [^\n]*?grind_render=)([0-9,]+)', hold_signs, self.capture)
        row = next(r for r in analyze(capture)['results'] if r['name'] == 'ME_signs_only')
        self.assertFalse(row['ME_comparison_exercised_in_both_repeats'])
        self.assertFalse(row['full_ME_repeatable_frame_gain'])


if __name__=='__main__':
    unittest.main()
