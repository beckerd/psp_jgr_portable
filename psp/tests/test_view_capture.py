"""Manual capture arming, repeated captures and invalid-frame exclusion."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class ViewCaptureTests(unittest.TestCase):
    def test_state_and_automatic_spike_compatibility(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'capture'
            subprocess.run(['cc', '-O1', '-g', '-std=gnu99', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-DJGR_DIAGNOSTICS=1', '-DJGR_FPS_LOGGING=1', '-DJGR_VIEW_CAPTURE=1',
                            '-Ipsp/src', '-Ipsp/tests/stubs', 'psp/tests/view_capture.c', 'psp/src/fps_profile.c', '-o', str(exe)],
                           cwd=ROOT, check=True, capture_output=True, text=True)
            result = subprocess.run([str(exe)], check=True, capture_output=True, text=True)
            self.assertIn('checks passed', result.stdout)


if __name__ == '__main__':
    unittest.main()
