"""List ownership and bounded parsing, including interrupted cached-asset reads."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class List2dTests(unittest.TestCase):
    def test_loader_failures_and_prepared_lists(self):
        assets = os.environ.get('JGR_TEST_MENU_ASSETS')
        paths = []
        if assets:
            paths = [str(Path(assets) / name) for name in
                     ('title_lists.bin', 'markedit_lists.bin')]
        with tempfile.TemporaryDirectory(prefix='jgr-list2d-') as tmp:
            executable = Path(tmp) / 'test'
            subprocess.run(['cc', '-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-Ipsp/src', '-Ipsp/tests/stubs', 'psp/tests/list2d_loader.c',
                            '-o', str(executable)], cwd=ROOT, check=True)
            result = subprocess.run([str(executable), *paths], cwd=ROOT,
                                    capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('ownership checks passed', result.stdout)
            self.assertEqual(result.stdout.count('valid asset '), len(paths))
            if paths:
                print(result.stdout, end='')


if __name__ == '__main__':
    unittest.main()
