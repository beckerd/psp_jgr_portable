"""Whole-game vehicle shadow calibration and exact runtime geometry checks."""
import importlib.util
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class VehicleShadows(unittest.TestCase):
    def test_calibration_and_runtime(self):
        assets = os.environ.get('JGR_TEST_ASSETS')
        if not assets:
            self.skipTest('Set JGR_TEST_ASSETS to prepared game assets')
        assets = Path(assets)
        spec = importlib.util.spec_from_file_location('shadow_assets', ROOT/'decompile/tools/vehicle_shadow_assets.py')
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        text, reports = module.generate(assets)
        self.assertEqual(text, (ROOT/'psp/src/vehicle_shadow_data.inc').read_text())
        chosen = {r['path']: r for r in reports if r['selected']}
        self.assertEqual(sum(len(r['selected']) for r in chosen.values() if r['kind'] == 'jgs'), 78)
        self.assertEqual(sum(len(r['selected']) for r in chosen.values() if r['kind'] == 'jgc'), 140)
        self.assertEqual(len(chosen), 44)
        self.assertEqual(len(chosen['stage1_obj.jgs']['selected']), 16)
        self.assertEqual(len(chosen['traffic1.jgc']['selected']), 18)
        self.assertEqual(len(chosen['movie02.jgc']['selected']), 8)
        # Police/tank/bike geometry, statue props, trains and unrelated movie
        # shadows are explicitly checked for no changes, not silently omitted.
        negative = {'policevehicles.jgc', 'chars_compact.jgc', 'stage2_obj.jgs',
                    'traffic2.jgc', 'benten_train.jgc', 'bantam_train.jgc',
                    'heliwreck.jgc', 'movie04.jgc', 'ending25.jgc'}
        self.assertFalse(negative & chosen.keys())
        with tempfile.TemporaryDirectory(prefix='jgr-vehicle-shadows-') as tmp:
            exe, manifest = Path(tmp)/'test', Path(tmp)/'selection.txt'
            subprocess.run(['cc', '-std=c11', '-O1', '-g', '-Wall', '-Wextra',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-Ipsp/tests/render_stubs', '-Ipsp/src', 'psp/tests/vehicle_shadows.c',
                            '-lm', '-o', str(exe)], cwd=ROOT, check=True)
            for r in reports:
                if r['path'] not in chosen and r['path'] not in negative:
                    continue
                with self.subTest(bank=r['path']):
                    manifest.write_text(str(len(r['selected']))+'\n'+''.join(
                        '%d %.12g\n' % (p['batch'], p['local_lift']) for p in r['selected']))
                    subprocess.run([str(exe), str(assets/r['path']), str(manifest)], check=True, timeout=30)


if __name__ == '__main__':
    unittest.main()
