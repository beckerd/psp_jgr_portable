"""Strip runs for the packets of posed models outside the player's and the
pedestrians' scopes (officers, vehicles, rival gang members, traffic, props,
pickups): the encoder on made-up triangle lists, which packets get them, and
every prepared model drawn with and without them."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / 'psp' / 'src'


class ActorStrips(unittest.TestCase):
    def test_runs_draw_the_lists_own_triangles(self):
        with tempfile.TemporaryDirectory(prefix='jgr-actor-strips-') as directory:
            exe = Path(directory) / 'actor-strips'
            subprocess.run([
                'cc', '-std=gnu11', '-O1', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                '-Wno-unused-function', '-Ipsp/tests/stubs', '-Ipsp/src', 'psp/tests/actor_strips.c', '-o', str(exe)],
                cwd=ROOT, check=True)
            out = subprocess.run([str(exe)], cwd=directory, check=True, capture_output=True, text=True).stdout
        self.assertIn('actor strips: ok', out)

    def test_which_packets_get_them(self):
        text = (SRC / 'charanim.c').read_text()
        build = text[text.index('static int draw_ge_skin_range('):text.index('static int draw_ge_skin(Chars *c')]
        # Neither a captured packet, nor a pedestrian's, nor the player's changes, whichever
        # form the player's switch selects (chars_player_mesh_mode: psp/tests/player_mesh.c
        # compares the two).
        self.assertEqual(build.count('int actor_runs=JGR_ACTOR_STRIPS && !capture && !ped_packet_scope && !player_mesh_scope;'), 1)
        self.assertEqual(build.count('int compact=!capture && ((ped_packet_scope && ped_packet_enabled) || player_compact || actor_runs);'), 1)
        # Their records stay as they are: no search for equal ones, the runs alone.
        self.assertEqual(build.count('int strip=actor_runs ? 0:compact_ped_packet(vertices,stride,joined,&nvert,&nidx);'), 1)
        self.assertEqual(build.count('if(!strip && (player_compact || actor_runs))'), 1)
        self.assertLess(build.index('int actor_runs='), build.index('GePacket *cached=packet_slot(c,b,ch->nbones,grouped,compact);'))
        self.assertEqual(text.count('#define JGR_ACTOR_STRIPS 1\n'), 1)

    def test_every_prepared_model_draws_the_same_triangles(self):
        assets = os.environ.get('JGR_TEST_ASSETS')
        if not assets:
            self.skipTest('Set JGR_TEST_ASSETS for the prepared model banks')
        banks = sorted(str(path) for path in Path(assets).glob('*.jgc'))
        self.assertTrue(banks)
        dead = '-Wl,-dead_strip' if sys.platform == 'darwin' else '-Wl,--gc-sections'
        results = []
        with tempfile.TemporaryDirectory(prefix='jgr-actor-models-') as directory:
            for strips in (0, 1):
                exe = Path(directory) / f'actor-models{strips}'
                built = subprocess.run([
                    'cc', '-O1', '-g', '-std=gnu99', '-ffp-contract=off', '-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all', '-ffunction-sections', '-fdata-sections', dead,
                    '-DJGR_PORTABLE_ASSETS=1', '-DJGR_DIAGNOSTICS=0', f'-DJGR_ACTOR_STRIPS={strips}',
                    '-Ipsp/src', '-Ipsp/tests/stubs', '-Ipsp/tests/render_stubs',
                    '-include', 'psp/tests/host_hud_tables.h', 'psp/tests/actor_models.c',
                    'psp/src/charpose.c', 'psp/src/ped_render_job.c', 'psp/src/pedestrian_me.c',
                    '-lm', '-o', str(exe)], cwd=ROOT, capture_output=True, text=True)
                self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
                lines, read, indices = [], 0, 0
                # some banks at a time: a packet store that fills up is part of the comparison
                for first in range(0, len(banks), 40):
                    ran = subprocess.run([str(exe), *banks[first:first + 40]], cwd=directory,
                                         capture_output=True, text=True, timeout=600)
                    self.assertEqual(ran.returncode, 0, ran.stderr[-2000:])
                    lines += ran.stdout.splitlines()
                    total = ran.stderr.split()
                    self.assertEqual(total[0::2], ['banks', 'indices'], ran.stderr[-2000:])
                    read += int(total[1])
                    indices += int(total[3])
                results.append((lines, read, indices))
        (plain, plain_banks, plain_indices), (runs, runs_banks, runs_indices) = results
        self.assertTrue(plain_banks and plain_banks == runs_banks)
        self.assertTrue(plain)
        # The same triangles in the same order and state, model by model, pose by pose,
        # from new packets and from kept ones; fewer index-vertices to send.
        self.assertEqual(plain, runs)
        self.assertLess(runs_indices, plain_indices)
        print(f'{plain_banks} banks, {len(plain)} draws: the same triangles; index-vertices {plain_indices} -> {runs_indices}')


if __name__ == '__main__':
    unittest.main()
