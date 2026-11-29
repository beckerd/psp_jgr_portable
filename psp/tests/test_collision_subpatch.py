"""Conservative subpatch rejection against the unchanged collision path."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class CollisionSubpatchTests(unittest.TestCase):
    def run_fixture(self, extra_flags=(), fixture='collision_subpatch'):
        assets = os.environ.get('JGR_TEST_ASSETS')
        if not assets:
            self.skipTest('Set JGR_TEST_ASSETS to prepared city collision banks')
        with tempfile.TemporaryDirectory(prefix='jgr-collision-subpatch-') as tmp:
            exe = Path(tmp)/'probe'
            cmd = ['cc', '-std=gnu99', '-O1', '-g', '-ffp-contract=off',
                   '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                   '-ffunction-sections', '-fdata-sections', '-DJGR_PORTABLE_ASSETS=1',
                   '-DJGR_DIAGNOSTICS=0', '-Ipsp/src', '-Ipsp/tests/render_stubs', '-Ipsp/tests/stubs',
                   '-include', 'psp/tests/host_hud_tables.h',
                   '-DSOURCE_DATA_POINTER_ADDRESS(p)=((uintptr_t)(p)&0x3fffffffu)', *extra_flags,
                   f'psp/tests/{fixture}.c',
                   '-Wl,-dead_strip' if sys.platform == 'darwin' else '-Wl,--gc-sections',
                   '-lm', '-o', str(exe)]
            subprocess.run(cmd, cwd=ROOT, check=True, capture_output=True, text=True)
            result = subprocess.run([str(exe), str(Path(assets).resolve())], cwd=ROOT,
                                    capture_output=True, text=True, timeout=180)
            self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
            self.assertIn('checks passed', result.stdout)
            print(result.stdout, end='')

    def test_prepared_city_queries_match_reference(self):
        self.run_fixture()

    def test_compiled_out_fallback(self):
        self.run_fixture(('-DJGR_NO_SOURCE_SUBPATCH=1',))

    def test_moving_gang_floor_queries(self):
        self.run_fixture(fixture='gang_floor')


if __name__ == '__main__':
    unittest.main()
