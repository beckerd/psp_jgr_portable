"""Regressions for real PSP capture failures: 5650 display and ME timers."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class CaptureRuntimeTests(unittest.TestCase):
    def run_fixture(self, name, flags=()):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / name
            built = subprocess.run(['cc', '-O2', '-g', '-std=gnu99', '-Wall', '-Wextra',
                                    '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                                    '-ffp-contract=off', '-Ipsp/src', '-Ipsp/tests/stubs', *flags,
                                    f'psp/tests/{name}.c', '-lm', '-o', str(exe)],
                                   cwd=ROOT, capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            ran = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)

    def test_rgb565_and_rgba8888_capture_and_short_writes(self):
        self.run_fixture('render_capture')

    def test_diagnostic_me_scalar_transform_has_no_profiler_calls(self):
        self.run_fixture('scalar_transform_profile', ('-D__PSP__', '-DJGR_DIAGNOSTICS=1'))


if __name__ == '__main__':
    unittest.main()
