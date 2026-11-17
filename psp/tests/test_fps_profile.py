"""Presentation timing, safe-point reports and bounded retention without PSP I/O."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class FpsProfileTests(unittest.TestCase):
    def test_summary_only_latching_boundaries_wrap_and_safe_point_reporting(self):
        exe = Path(self.tmp.name) / 'fps-summary'
        subprocess.run(['cc', '-O1', '-g', '-std=gnu99', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-DJGR_DIAGNOSTICS=0', '-DJGR_FPS_LOGGING=0', '-DJGR_FPS_SUMMARY=1',
                        '-Ipsp/src', 'psp/tests/fps_summary.c', 'psp/src/fps_profile.c',
                        '-o', str(exe)], cwd=ROOT, check=True, capture_output=True, text=True)
        subprocess.run([str(exe)], check=True, timeout=30)

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(prefix='jgr-fps-')
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.exe = Path(cls.tmp.name) / 'fps-profile'
        subprocess.run([
            'cc', '-O1', '-g', '-std=gnu99', '-Wall', '-Wextra', '-Werror',
            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
            '-DJGR_DIAGNOSTICS=0', '-DJGR_FPS_LOGGING=1', '-Ipsp/src',
            'psp/tests/fps_profile.c', 'psp/src/fps_profile.c', '-o', str(cls.exe),
        ], cwd=ROOT, check=True, capture_output=True, text=True)

    def run_case(self, case):
        ran = subprocess.run([str(self.exe), case], cwd=ROOT,
                             capture_output=True, text=True, timeout=30)
        self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
        self.assertIn('FPS checks passed', ran.stdout)

    def test_cadence(self):
        for interval in ('33333', '40000', '50000'):
            with self.subTest(interval=interval):
                self.run_case(interval)

    def test_loading_pause_and_stage_boundaries(self):
        self.run_case('boundaries')

    def test_submitted_frame_owns_metadata(self):
        self.run_case('latching')

    def test_clock_wrap_long_session_and_hitches(self):
        self.run_case('wrap')

    def test_bounded_history_and_cumulative_safe_point_reports(self):
        self.run_case('retention')

    def test_disjoint_cpu_phases_and_latched_scene(self):
        self.run_case('cpu')

    def test_player_children_ticks_cleanup_and_latching(self):
        self.run_case('player')

    def test_player_details_preserve_parents_nesting_calls_and_frame_ownership(self):
        self.run_case('player_detail')

    def test_prop_children_both_passes_latching_and_clock_wrap(self):
        self.run_case('props')

    def test_grind_splits_prefetch_lights_lifts_and_both_sign_passes(self):
        self.run_case('grind_props')

    def test_city_and_effect_details_reconcile_latch_and_reject_invalid_samples(self):
        self.run_case('render_detail')

    def test_house_details_sample_one_in_eight_frames_and_preserve_both_passes(self):
        self.run_case('house_detail')

    def test_grind_details_sample_one_in_eight_frames_and_preserve_both_passes(self):
        self.run_case('grind_detail')

    def test_slowest_full_windows_survive_recent_history_wrap(self):
        self.run_case('slow')

    def test_periodic_city_samples_latch_scene_retain_slow_frames_and_log_only_at_checkpoints(self):
        (Path(self.tmp.name) / 'pspkernel.h').write_text('unsigned sceKernelGetSystemTimeLow(void);\n')
        for schedule in (0, 1):
            with self.subTest(schedule_probe=schedule):
                exe = Path(self.tmp.name) / f'city-movement-samples-{schedule}'
                subprocess.run([
                    'cc', '-O1', '-g', '-std=gnu99', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                    '-DJGR_DIAGNOSTICS=0', '-DJGR_FPS_LOGGING=1', '-DJGR_CITY_MOVEMENT_SAMPLES=1',
                    '-DJGR_CITY_TIMING=1', f'-DJGR_GE_SCHEDULE_PROBE={schedule}',
                    '-I'+self.tmp.name, '-Ipsp/src', 'psp/tests/fps_profile.c', 'psp/src/fps_profile.c', '-o', str(exe),
                ], cwd=ROOT, check=True, capture_output=True, text=True)
                ran = subprocess.run([str(exe), 'city_samples'], cwd=ROOT,
                                     capture_output=True, text=True, timeout=30)
                self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
                self.assertIn('FPS checks passed', ran.stdout)

    def test_disabled_collector_has_no_runtime_storage(self):
        obj = Path(self.tmp.name) / 'disabled.o'
        subprocess.run(['cc', '-O2', '-DJGR_DIAGNOSTICS=0', '-DJGR_FPS_LOGGING=0',
                        '-DJGR_CITY_MOVEMENT_SAMPLES=1',
                        '-Ipsp/src', '-c', 'psp/src/fps_profile.c', '-o', str(obj)],
                       cwd=ROOT, check=True, capture_output=True, text=True)
        symbols = subprocess.check_output(['nm', str(obj)], text=True)
        self.assertNotIn('profile', symbols)
        self.assertNotIn('city_samples', symbols)
        source = Path(self.tmp.name) / 'disabled-scope.c'
        source.write_text('#include "fps_player_scope.h"\n#include "fps_player_detail.h"\n#include "fps_render_detail.h"\n'
                          'void disabled_scope(void){FPS_PLAYER_SCOPE(x,FPS_PLAYER_WORLD);'
                          'FPS_PLAYER_DETAIL(y,FPS_DETAIL_ANIMATION);'
                          'FPS_RENDER_DETAIL(z,FPS_RENDER_PICKUPS);'
                          'FPS_PROP_PHASE(FPS_PROP_TRAFFIC);}\n')
        # No clock declaration or collector linkage is needed when disabled.
        subprocess.run(['cc', '-O2', '-Wall', '-Werror', '-DJGR_FPS_LOGGING=0',
                        '-Ipsp/src', '-c', str(source), '-o', str(obj)],
                       cwd=ROOT, check=True, capture_output=True, text=True)
        symbols = subprocess.check_output(['nm', '-u', str(obj)], text=True)
        self.assertNotIn('fps_profile', symbols)
        self.assertNotIn('sceKernel', symbols)
        # Installer replay must stay independent even if a caller enables FPS.
        source.write_text('#include "fps_player_detail.h"\n#include "fps_render_detail.h"\n'
                          'void installer(void){FPS_PLAYER_DETAIL(x,FPS_DETAIL_BODY);'
                          'FPS_RENDER_DETAIL(y,FPS_RENDER_ATTACHED_PAINT);}\n')
        subprocess.run(['cc', '-O2', '-Wall', '-Werror', '-DJGR_FPS_LOGGING=1',
                        '-DJGR_DEVICE_SETUP=1', '-Ipsp/src', '-c', str(source), '-o', str(obj)],
                       cwd=ROOT, check=True, capture_output=True, text=True)
        symbols = subprocess.check_output(['nm', '-u', str(obj)], text=True)
        self.assertNotIn('fps_profile', symbols)
        self.assertNotIn('sceKernel', symbols)

    def test_real_log_checkpoint_flushes_fps_and_excludes_io(self):
        exe = Path(self.tmp.name) / 'fps-checkpoint'
        subprocess.run([
            'cc', '-O1', '-g', '-std=gnu99', '-Wall', '-Werror',
            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
            '-DJGR_DIAGNOSTICS=0', '-DJGR_FPS_LOGGING=1', '-DTEST_LOG_CHECKPOINT',
            '-Ipsp/src', 'psp/tests/fps_profile.c', 'psp/src/fps_profile.c',
            '-o', str(exe),
        ], cwd=ROOT, check=True, capture_output=True, text=True)
        ran = subprocess.run([str(exe), 'checkpoint'], cwd=ROOT,
                             capture_output=True, text=True, timeout=30)
        self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
        self.assertIn('FPS checks passed', ran.stdout)


if __name__ == '__main__':
    unittest.main()
