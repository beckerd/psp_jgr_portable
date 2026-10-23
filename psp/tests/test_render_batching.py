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
            if name == 'animated_props':
                source = (ROOT / 'psp/src/charanim.c').read_text()
                begin = source.index('void chars_draw_material_pass(')
                end = source.index('\nvoid chars_draw_material(', begin)
                reference = source[begin:end].replace('void chars_draw_material_pass(', 'void material_reference(')
                gate = '''    if(only_pass>=0) {
        plan=draw_plan_get(c,(unsigned)ci,plan_kind);
        if(!material_plan_has_pass(c,(unsigned)ci,plan_kind,(unsigned)only_pass,plan))return;
    }
'''
                self.assertEqual(reference.count(gate), 1)
                (tmp / 'material_reference.inc').write_text(reference.replace(gate, ''))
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

    def test_animated_empty_passes_and_idle_barrier_cache(self):
        self.fixture('animated_props', ['shibuya_gates.jgc', 'kogane_house.jgc',
                     'kogane_cover.jgc', 'benten_train.jgc', 'bantam_train.jgc',
                     'benten_openings.jgc', 'bantam_openings.jgc', 'shibuya_doors.jgc'],
                     ['psp/src/charpose.c', 'psp/src/ped_render_job.c', 'psp/src/pedestrian_me.c'])

    def test_traffic_transform_and_material_reuse(self):
        self.fixture('traffic_render_reuse', [f'traffic{i}.jgc' for i in (1, 2, 3, 5, 6)],
                     ['psp/src/charpose.c', 'psp/src/ped_render_job.c', 'psp/src/pedestrian_me.c',
                      'psp/src/scene.c', 'psp/src/traffic_bounds.c'])

    def test_static_placement_reuse_and_proxy_equivalence(self):
        self.fixture('static_placements', [])

    def test_city_preparation_early_boxes_and_candidate_lists(self):
        self.fixture('stage_prepare', [f'stage{i}.jgs' for i in (1, 2, 3, 5, 6)])


if __name__ == '__main__':
    unittest.main()
