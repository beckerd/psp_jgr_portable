"""Check the title resolve's pixels and EDRAM ownership under sanitizers."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class TitleSmoothingTests(unittest.TestCase):
    @unittest.skipUnless(os.environ.get('JGR_TEST_ASSETS'), 'prepared title bank required')
    def test_title_logo_draws(self):
        from psp.tests.test_render_batching import RenderBatchingTests
        RenderBatchingTests.fixture(self, 'title_logo_render', ['title.jgc'],
            ['psp/src/charpose.c', 'psp/src/ped_render_job.c', 'psp/src/pedestrian_me.c'])

    def test_tiled_resolve(self):
        with tempfile.TemporaryDirectory(prefix='jgr-title-smoothing-') as tmp:
            executable = Path(tmp) / 'test'
            subprocess.run(['cc', '-std=c11', '-O1', '-g', '-DJGR_TEST_GFX=1',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            'psp/tests/title_smoothing.c', '-lm', '-o', str(executable)],
                           cwd=ROOT, check=True)
            result = subprocess.run([str(executable)], capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('checks passed', result.stdout)


if __name__ == '__main__':
    unittest.main()
