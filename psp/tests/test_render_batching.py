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
    def fixture(self, name, assets, sources=(), defines=()):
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
            if name == 'stage_prepare':
                # Compare identical current-frame inputs to the frozen old
                # finalizer, including deferred guards and overflow paths.
                stage = (ROOT / 'psp/src/stage.c').read_text()
                work = 'static struct {unsigned old_objects,new_objects,old_batches,new_batches,fused,fallback;} finish_work;\n'
                stage = stage.replace('#include "stage_draw_list.inc"', work + '#include "stage_draw_list_work.inc"')
                marker = 'void stage_prepare_draw(Stage *s,'
                self.assertEqual(stage.count(marker), 1)
                stage = stage.replace(marker, '#include "stage_finalize_check.inc"\n' + marker)
                stage = stage.replace('stage_finish_preparation(s);', 'finish_compare(s);')
                lists = (ROOT / 'psp/src/stage_draw_list.inc').read_text()
                begin = lists.index('static void stage_finish_preparation(')
                end = lists.index('static void draw_pass(', begin)
                fused = lists[begin:end]
                fused = fused.replace('for(unsigned at=0;at<input_count;at++) {',
                                      'for(unsigned at=0;at<input_count;at++) { finish_work.new_objects++;')
                fused = fused.replace('for(unsigned b=o->first_batch;b<o->first_batch+o->n_batch;b++) {',
                                      'for(unsigned b=o->first_batch;b<o->first_batch+o->n_batch;b++) { finish_work.new_batches++;')
                (tmp / 'stage_draw_list_work.inc').write_text(lists[:begin] + fused + lists[end:])
                (tmp / 'stage.c').write_text(stage)
            if name == 'stage_occlusion':
                # Instrument host copies only: no counters/timers in the PSP build.
                visibility = (ROOT / 'psp/src/stage_visibility.inc').read_text()
                oracle = (ROOT / 'psp/tests/stage_occlusion_reference.inc').read_text()
                def instrument(text):
                    gate = 'for(unsigned at=0;at<scan_count;at++) {'
                    self.assertIn(gate, text)
                    text = text.replace(gate, gate + ' work.gate_objects++;', 1)
                    count = 'indices+=s->batch[b].n_idx;'
                    self.assertEqual(text.count(count), 1)
                    return text.replace(count, '{work.batch_reads++;' + count + '}')
                visibility = instrument(visibility)
                near = 'float near_w=visibility_dot(clip+12,box->center)+clip[15]-.2f;'
                self.assertEqual(visibility.count(near), 1)
                visibility = visibility.replace(near, 'work.depth_objects++;' + near)
                oracle = instrument(oracle)
                self.assertEqual(oracle.count('near_distance[i]=near_w;'), 1)
                oracle = oracle.replace('near_distance[i]=near_w;', 'work.depth_objects++;near_distance[i]=near_w;')
                (tmp / 'stage_occlusion_oracle.inc').write_text(oracle)
                (tmp / 'stage_visibility_work.inc').write_text(visibility)
                stage = (ROOT / 'psp/src/stage.c').read_text()
                (tmp / 'stage.c').write_text(stage.replace('#include "stage_visibility.inc"',
                                                          '#include "stage_visibility_work.inc"'))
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
                       *sources, *defines, '-lm', '-o', str(exe)]
            built = subprocess.run(command, cwd=ROOT, capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            directory = os.environ.get('JGR_TEST_ASSETS')
            args = [str(Path(directory) / n) for n in assets] if directory else []
            ran = subprocess.run([str(exe), *args], cwd=ROOT, capture_output=True, text=True, timeout=120)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
            self.assertIn('checks passed', ran.stdout)
            print(ran.stdout.strip())

    def test_material_state_reuse_matches_previous_renderer(self):
        self.fixture('material_state', ['shibuya_gates.jgc', 'shibuya_doors.jgc',
                     'traffic1.jgc', 'paintspray.jgc', 'kogane_house.jgc', 'tagarrows.jgc'],
                     ['psp/src/charpose.c', 'psp/src/ped_render_job.c', 'psp/src/pedestrian_me.c'])

    def test_effects_fixed_pose_and_arrow_moving_view_equivalence(self):
        self.fixture('effects_preparation', ['paintspray.jgc', 'tagarrows.jgc'],
                     ['psp/src/charpose.c', 'psp/src/ped_render_job.c', 'psp/src/pedestrian_me.c'])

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

    def test_traffic_bypass_skips_render_work_and_restores_geometry(self):
        self.fixture('traffic_render_bypass', ['traffic1.jgc'],
                     ['psp/src/charpose.c', 'psp/src/ped_render_job.c', 'psp/src/pedestrian_me.c',
                      'psp/src/scene.c', 'psp/src/traffic_bounds.c'])

    def test_static_placement_reuse_and_proxy_equivalence(self):
        self.fixture('static_placements', [])

    def test_city_preparation_early_boxes_and_candidate_lists(self):
        self.fixture('stage_prepare', [f'stage{i}.jgs' for i in (1, 2, 3, 5, 6)])

    def test_city_forward_distance_bounds_and_saved_views(self):
        self.fixture('stage_distance', [f'stage{i}.jgs' for i in (1, 2, 3, 5, 6)])

    def test_occlusion_work_preserves_moving_camera_visibility(self):
        self.fixture('stage_occlusion', [f'stage{i}.jgs' for i in (1, 2, 3, 5, 6)])

    def test_city_submission_bypass_preserves_preparation_and_props(self):
        self.fixture('stage_city_submission', [])

    def test_city_cpu_selective_scopes_preserve_rendering(self):
        self.fixture('stage_city_submission', [], defines=['-DJGR_CITY_HYPOTHESES=1'])

    def test_gpu_texture_override_preserves_geometry_depth_and_other_passes(self):
        self.fixture('stage_gpu_focus', [])

    def test_city_hunt_masks_cached_and_clipped_draws_only(self):
        self.fixture('stage_city_hunt', [])


if __name__ == '__main__':
    unittest.main()
