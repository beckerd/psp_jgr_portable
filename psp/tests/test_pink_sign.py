"""Only the pink lettering replay is added to the main renderer."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class PinkSign(unittest.TestCase):
    def test_submission(self):
        with tempfile.TemporaryDirectory(prefix='jgr-pink-sign-') as tmp:
            exe = Path(tmp) / 'test'
            subprocess.run(['cc', '-std=c11', '-O1', '-g', '-fsanitize=address,undefined',
                            '-fno-sanitize-recover=all', '-Ipsp/tests/render_stubs', '-Ipsp/src',
                            'psp/tests/pink_sign_render.c', '-lm', '-o', str(exe)],
                           cwd=ROOT, check=True)
            subprocess.run([str(exe)], check=True, timeout=30)

    def test_prepared_bank_calibration(self):
        assets = os.environ.get('JGR_TEST_ASSETS')
        if not assets:
            self.skipTest('Set JGR_TEST_ASSETS to prepared Shibuya assets')
        with tempfile.TemporaryDirectory(prefix='jgr-pink-bank-') as tmp:
            output, report = Path(tmp) / 'selection.inc', Path(tmp) / 'report.json'
            subprocess.run(['python3', 'decompile/tools/pink_sign_depth_assets.py',
                            str(Path(assets) / 'stage1.jgs'), '--out', str(output),
                            '--report', str(report)], cwd=ROOT, check=True)
            self.assertEqual(output.read_bytes(), (ROOT / 'psp/src/stage_sign_depth_data.inc').read_bytes())


if __name__ == '__main__':
    unittest.main()
