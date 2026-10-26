"""Plane boundary decisions and scalar ME hierarchy arithmetic equivalence."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class ClipBoxes(unittest.TestCase):
    def test_boundaries_and_worker_matrices(self):
        with tempfile.TemporaryDirectory(prefix='jgr-box-math-') as tmp:
            exe = Path(tmp) / 'check'
            subprocess.run(['cc', '-std=gnu99', '-O2', '-ffp-contract=off',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-Ipsp/src', '-Ipsp/tests/stubs', 'psp/tests/clip_boxes.c',
                            '-lm', '-o', str(exe)], cwd=ROOT, check=True)
            subprocess.run([str(exe)], check=True, timeout=30)


if __name__ == '__main__':
    unittest.main()
