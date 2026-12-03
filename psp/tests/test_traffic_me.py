"""ME traffic equivalence, bounded work and transport ownership."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class TrafficMeTests(unittest.TestCase):
    def test_reference_world_and_transport_faults(self):
        if not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set JGR_TEST_ASSETS to prepared traffic banks')
        with tempfile.TemporaryDirectory(prefix='jgr-traffic-') as tmp:
            exe = Path(tmp) / 'traffic'
            dead = '-Wl,-dead_strip' if sys.platform == 'darwin' else '-Wl,--gc-sections'
            command = ['cc', '-O1', '-g', '-std=gnu99', '-ffp-contract=off',
                       '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                       '-ffunction-sections', '-fdata-sections', dead,
                       '-DJGR_PORTABLE_ASSETS=1', '-DJGR_DIAGNOSTICS=0',
                       '-Ipsp/src', '-Ipsp/tests/stubs',
                       '-include', 'psp/tests/host_hud_tables.h',
                       'psp/tests/traffic_me.c', 'psp/src/traffic_job.c',
                       'psp/src/pathworld.c', 'psp/src/pathobject.c',
                       'psp/src/pathcoll.c', 'psp/src/scene.c', 'psp/src/collide.c',
                       '-lm', '-o', str(exe)]
            built = subprocess.run(command, cwd=ROOT, capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            assets = os.environ.get('JGR_TEST_ASSETS')
            ran = subprocess.run([str(exe), *([assets] if assets else [])], cwd=ROOT,
                                 capture_output=True, text=True, timeout=120)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
            self.assertIn('checks passed', ran.stdout)
            print(ran.stdout.strip())


if __name__ == '__main__':
    unittest.main()
