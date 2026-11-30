"""Independent pre-audit oracles for command, pose, skin and audio changes."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class PerformanceKernelTests(unittest.TestCase):
    def run_fixture(self, name, sources=(), cwd=ROOT):
        with tempfile.TemporaryDirectory(prefix='jgr-performance-') as tmp:
            exe = Path(tmp)/name
            cmd = ['cc', '-std=gnu99', '-O1', '-g', '-ffp-contract=off',
                   '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                   '-ffunction-sections', '-fdata-sections', '-DJGR_PORTABLE_ASSETS=1',
                   '-DJGR_DIAGNOSTICS=0', '-Ipsp/src', '-Ipsp/tests/render_stubs', '-Ipsp/tests/stubs',
                   '-include', 'psp/tests/host_hud_tables.h',
                   '-DSOURCE_DATA_POINTER_ADDRESS(p)=((uintptr_t)(p)&0x3fffffffu)',
                   f'psp/tests/{name}.c', *sources,
                   '-Wl,-dead_strip' if sys.platform == 'darwin' else '-Wl,--gc-sections', '-lm', '-o', str(exe)]
            build = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout+build.stderr)
            run = subprocess.run([str(exe)], cwd=cwd, capture_output=True, text=True, timeout=120)
            self.assertEqual(run.returncode, 0, run.stdout+run.stderr)
            self.assertIn('checks passed', run.stdout)
            print(run.stdout, end='')

    def test_ge_words_and_publication(self):
        self.run_fixture('performance_ge')

    def test_float_representations_and_exact_arithmetic(self):
        self.run_fixture('performance_float')

    def test_pose_and_bounded_skinning(self):
        self.run_fixture('performance_pose', ['psp/src/charpose.c', 'psp/src/ped_render_job.c'])

    def test_collision_reuse_and_register_ownership(self):
        self.run_fixture('performance_collision')

    def test_parked_vehicle_motion_and_collision(self):
        self.run_fixture('parked_motion', ['psp/src/collide.c'])

    def test_graffiti_soul_contact_and_animation(self):
        self.run_fixture('graffiti_souls', ['psp/src/graffiti_souls.c', 'psp/src/canplay.c', 'psp/src/story.c'])

    def test_graffiti_editor_input_and_canvas(self):
        self.run_fixture('graffiti_editor')

    def test_camera_obstruction_and_nearest_cache_isolation(self):
        self.run_fixture('collision_any')

    def test_pedestrian_cache_ownership(self):
        self.run_fixture('performance_ped_cache', ['psp/src/charpose.c', 'psp/src/ped_render_job.c', 'psp/src/pedestrian_me.c'])

    def test_osb_lookahead(self):
        self.run_fixture('osb_lookahead', ['psp/src/osb.c'])

    def test_sample_exact_audio(self):
        assets = os.environ.get('JGR_TEST_ASSETS')
        if not assets:
            self.skipTest('Set JGR_TEST_ASSETS for converted audio tables')
        self.run_fixture('performance_audio', ['psp/src/'+s+'.c' for s in (
            'osb', 'smsb', 'adx', 'movie_voice', 'source_data_reverb_parameters',
            'source_data_audio_spatial_tables', 'source_data_smsb_tables',
            'source_data_io', 'source_data_sections', 'source_data_pointers')], ROOT/assets)


if __name__ == '__main__':
    unittest.main()
