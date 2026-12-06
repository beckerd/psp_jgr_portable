"""ME scalar kernels: CPU equivalence, bounded work and cancellation replay."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class PedestrianMeTests(unittest.TestCase):
    def run_fixture(self, name, sources, args=()):
        with tempfile.TemporaryDirectory(prefix='jgr-ped-me-') as tmp:
            exe = Path(tmp) / name
            dead = '-Wl,-dead_strip' if sys.platform == 'darwin' else '-Wl,--gc-sections'
            # The encounter programs read the ordinary draw as plain triangle lists
            # (actor_render.c), the form the worker's packets have. JGR_ACTOR_STRIPS
            # only writes a packet's index list again as strip runs;
            # test_actor_strips.py compares the two forms for every model.
            cmd = ['cc', '-O1', '-g', '-std=gnu99', '-ffp-contract=off',
                   '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                   '-ffunction-sections', '-fdata-sections', dead,
                   '-DJGR_PORTABLE_ASSETS=1', '-DJGR_ACTOR_STRIPS=0', '-Ipsp/src', '-Ipsp/tests/stubs',
                   '-Ipsp/tests/render_stubs', '-include', 'psp/tests/host_hud_tables.h',
                   f'psp/tests/{name}.c', *sources, '-lm', '-o', str(exe)]
            built = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            ran = subprocess.run([str(exe), *map(str, args)], cwd=ROOT,
                                 capture_output=True, text=True, timeout=120)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
            self.assertIn('checks passed', ran.stdout)
            return ran.stdout

    def test_ground_matches_cpu(self):
        assets = os.environ.get('JGR_TEST_ASSETS')
        args = [Path(assets) / f'stage{n}.col' for n in (1, 2, 3, 5)] if assets else []
        self.run_fixture('pedestrian_ground', ['psp/src/collision_read.c'], args)

    def test_model_texture_wrap(self):
        assets = os.environ.get('JGR_TEST_ASSETS')
        args = [Path(assets) / 'chars_compact.jgc'] if assets else []
        self.run_fixture('model_texture_wrap', [], args)

    def test_native_render_matches_cpu(self):
        assets = os.environ.get('JGR_TEST_ASSETS')
        args = [Path(assets) / f'people{n}_compact.jgc' for n in (1, 2, 3, 5)] if assets else []
        self.run_fixture('pedestrian_render', ['psp/src/charpose.c', 'psp/src/ped_render_job.c',
                         'psp/src/pedestrian_me.c'], args)

    def test_load_time_strip_packing_preserves_ordered_triangles(self):
        assets = os.environ.get('JGR_TEST_ASSETS')
        args = [Path(assets) / f'people{n}_native.jpn' for n in (1, 2, 3, 5)] if assets else []
        output = self.run_fixture('pedestrian_packing', [], args)
        if os.environ.get('JGR_PED_PACK_REPORT'):
            Path(os.environ['JGR_PED_PACK_REPORT']).write_text(output)

    def test_consecutive_ticks_preserve_state_sounds_and_ownership(self):
        self.run_fixture('pedestrian_ticks', ['psp/src/collision_read.c'])

    def test_state_and_cancelled_jobs(self):
        self.run_fixture('pedestrian_state', ['psp/src/collision_read.c'])

    def test_encounter_render_commands_and_deadline_fallback(self):
        assets = os.environ.get('JGR_TEST_ASSETS')
        args = [Path(assets) / 'chars_compact.jgc'] if assets else []
        self.run_fixture('actor_render', ['psp/src/charpose.c', 'psp/src/ped_render_job.c',
                         'psp/src/pedestrian_me.c'], args)

    def test_persistent_visual_pipeline_ownership_and_latency(self):
        self.run_fixture('visual_pipeline', ['psp/src/charpose.c', 'psp/src/ped_render_job.c',
                         'psp/src/pedestrian_me.c'])

    def test_current_pose_nonblocking_fallback(self):
        self.run_fixture('pose_transport', [])

    def test_pedestrian_visual_pipeline_ownership(self):
        self.run_fixture('pedestrian_pipeline', ['psp/src/charpose.c', 'psp/src/ped_render_job.c',
                         'psp/src/pedestrian_me.c'])

    def test_encounter_nonblocking_draw_and_teardown_fence(self):
        self.run_fixture('actor_transport', ['psp/src/charpose.c', 'psp/src/ped_render_job.c',
                         'psp/src/pedestrian_me.c'])

    def test_rival_gpu_packet_test_preserves_me_preparation_and_poses(self):
        self.run_fixture('rival_actor', ['psp/src/charpose.c', 'psp/src/ped_render_job.c',
                         'psp/src/pedestrian_me.c'])

    def test_empty_and_compacted_occlusion(self):
        self.run_fixture('pedestrian_occlusion', ['psp/src/collision_read.c', 'psp/src/collide.c',
                         'psp/src/source_data_npc_squad_anim.c'])

    def test_cache_publication_and_audio_priority(self):
        self.run_fixture('pedestrian_scheduler', [])

    def test_async_transport_fencing(self):
        self.run_fixture('pedestrian_transport', [])

    def test_queued_pose_and_render_ownership(self):
        self.run_fixture('pedestrian_queue', [])


if __name__ == '__main__':
    unittest.main()
