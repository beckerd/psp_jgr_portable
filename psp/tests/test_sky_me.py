"""Sky ME geometry equivalence and nonblocking ownership."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class SkyMeTests(unittest.TestCase):
    def run_fixture(self, name, args=()):
        with tempfile.TemporaryDirectory(prefix='jgr-sky-me-') as tmp:
            exe = Path(tmp) / name
            dead = '-Wl,-dead_strip' if sys.platform == 'darwin' else '-Wl,--gc-sections'
            command = ['cc', '-O1', '-g', '-std=gnu99', '-ffp-contract=off',
                       '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                       '-ffunction-sections', '-fdata-sections', dead,
                       '-DJGR_PORTABLE_ASSETS=1', '-Ipsp/src', '-Ipsp/tests/stubs',
                       '-Ipsp/tests/render_stubs', '-include', 'psp/tests/host_hud_tables.h',
                       f'psp/tests/{name}.c', 'psp/src/sky_render_job.c',
                       'psp/src/charpose.c', 'psp/src/ped_render_job.c',
                       'psp/src/pedestrian_me.c', '-lm', '-o', str(exe)]
            built = subprocess.run(command, cwd=ROOT, capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            ran = subprocess.run([str(exe), *map(str, args)], cwd=ROOT,
                                 capture_output=True, text=True, timeout=120)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
            self.assertIn('checks passed', ran.stdout)
            print(ran.stdout.strip())

    def test_render_matches_cpu(self):
        assets = os.environ.get('JGR_TEST_ASSETS')
        names = ['staffsky.jgc', 'sky2.jgc', 'sky3.jgc', 'sky5.jgc', 'sky6.jgc']
        self.run_fixture('sky_render', [Path(assets) / n for n in names] if assets else [])

    def test_nonblocking_deadline_and_buffer_ownership(self):
        self.run_fixture('sky_transport')


if __name__ == '__main__':
    unittest.main()
