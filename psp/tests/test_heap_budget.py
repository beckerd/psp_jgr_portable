"""Reserved-heap accounting without probing allocations or changing the SDK."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class HeapBudgetTests(unittest.TestCase):
    def test_reservation_and_uncommitted_capacity(self):
        with tempfile.TemporaryDirectory(prefix='jgr-heap-budget-') as folder:
            folder = Path(folder)
            (folder / 'pspsysmem.h').write_text(
                'typedef int SceUID; typedef unsigned SceSize;\n'
                'void *sceKernelGetBlockHeadAddr(SceUID);\n')
            exe = folder / 'test'
            subprocess.run([
                'cc', '-std=c99', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                '-I' + str(folder), '-Ipsp/src', 'psp/src/heap_budget.c',
                'psp/tests/heap_budget.c', '-o', str(exe),
            ], cwd=ROOT, check=True)
            result = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('heap budget checks passed', result.stdout)


if __name__ == '__main__':
    unittest.main()
