"""Render output/state equivalence for pickup scopes and prop pass admission."""
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class RenderBatchingTests(unittest.TestCase):
    def fixture(self, name, assets, sources=()):
        with tempfile.TemporaryDirectory(prefix='jgr-render-batching-') as tmp:
            tmp = Path(tmp)
            stub = (ROOT / 'psp/tests/render_stubs/pspgu.h').read_text()
            stub = stub.replace('static struct { int enabled',
                                'static unsigned test_gu_calls,test_clut_loads;\nstatic struct { int enabled')
            stub = re.sub(r'(static inline [^{;]+\b(sceGu\w+)\([^;{]*\)\s*\{)',
                          lambda m: m[1] + 'test_gu_calls++;' +
                          ('test_clut_loads++;' if m[2] == 'sceGuClutLoad' else ''), stub)
            (tmp / 'pspgu.h').write_text(stub)
            main = (ROOT / 'psp/src/main.c').read_text()
            start = main.index('static void can_draw(')
            end = main.index('/* Rival paint mist:', start)
            loop = main[start:end]
            reference = loop[loop.index('static void cans_draw('):]
            self.assertEqual(reference.count('chars_actor_scope_begin(bank);'), 1)
            self.assertEqual(reference.count('chars_actor_scope_end();'), 1)
            reference = reference.replace('static void cans_draw(', 'static void cans_draw_reference(')
            reference = reference.replace('chars_actor_scope_begin(bank);', '').replace('chars_actor_scope_end();', '')
            (tmp / 'pickup_loop.inc').write_text(loop + reference)
            exe = tmp / name
            dead = '-Wl,-dead_strip' if sys.platform == 'darwin' else '-Wl,--gc-sections'
            command = ['cc', '-O1', '-g', '-std=gnu99', '-ffp-contract=off',
                       '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                       '-ffunction-sections', '-fdata-sections', dead,
                       '-DJGR_PORTABLE_ASSETS=1', '-I' + str(tmp), '-Ipsp/src',
                       '-Ipsp/tests', '-Ipsp/tests/stubs', '-Ipsp/tests/render_stubs',
                       '-include', 'psp/tests/host_hud_tables.h', f'psp/tests/{name}.c',
                       *sources, '-lm', '-o', str(exe)]
            built = subprocess.run(command, cwd=ROOT, capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            directory = os.environ.get('JGR_TEST_ASSETS')
            args = [str(Path(directory) / n) for n in assets] if directory else []
            ran = subprocess.run([str(exe), *args], cwd=ROOT, capture_output=True, text=True, timeout=120)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
            self.assertIn('checks passed', ran.stdout)
            print(ran.stdout.strip())

    def test_pickup_order_materials_mixed_banks_drops_and_fade(self):
        self.fixture('pickup_batch', ['cans.jgc', 'healthpickups.jgc'],
                     ['psp/src/charpose.c', 'psp/src/ped_render_job.c', 'psp/src/pedestrian_me.c'])

    def test_prop_passes_clipping_uv_overrides_and_empty_models(self):
        self.fixture('prop_passes', [f'stage{i}_obj.jgs' for i in (1, 2, 3, 5, 6)])


if __name__ == '__main__':
    unittest.main()
