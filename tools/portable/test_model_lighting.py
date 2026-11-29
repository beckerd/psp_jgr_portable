"""Offline shading policy for skaters, other actors and world geometry."""
import struct
import unittest
from model_recipes import HEADER, ROW, recipes


def modes(job):
    data = job['block']
    return [struct.unpack_from('<20I', data, HEADER.size + i * ROW.size + 608)
            for i in range(len(job['specs']))]


class ModelLighting(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.jobs = recipes()

    def test_world_vehicles_and_effects_do_not_receive_fixed_shading(self):
        for name in ('cans.jgc', 'cordon.jgc', 'policevehicles.jgc',
                     'enemyprojectiles.jgc', 'eventblast.jgc', 'eventflare.jgc',
                     'heliwreck.jgc', 'scene0100.jgc', 'scenefx.jgc',
                     *(f'traffic{i}.jgc' for i in (1, 2, 3, 5, 6))):
            for row in modes(self.jobs[name]):
                with self.subTest(asset=name):
                    self.assertFalse(row[8] & 1)

    def test_only_non_skater_characters_keep_their_bake_in_mixed_banks(self):
        for name in ('chars.jgc', 'chars_compact.jgc', 'playerlight.bin'):
            rows = modes(self.jobs[name])
            unlit = {*range(16), 22, 23, 24, 25, 26, 29, 35, 36, 37, 42, 43, 44, 65, 66, 67, 68, 70, 71, 72}
            for i in range(len(rows)):
                with self.subTest(asset=name, model=i):
                    self.assertEqual(bool(rows[i][8] & 1), i not in unlit)
        burning = modes(self.jobs['burning.jgc'])
        self.assertEqual([i for i,row in enumerate(burning) if row[8] & 1], [0, 1, 13, 14])
        for city in (1, 2, 3, 5):
            self.assertTrue(all(row[8] & 1 for row in modes(self.jobs[f'people{city}.jgc'])))

    def test_authored_runtime_lighting_remains(self):
        for i in range(35):
            rows = modes(self.jobs[f'movie{i:02d}.jgc'])
            self.assertTrue(all(row[9] in (1, 2) for row in rows))

    def test_skater_variants_have_source_colors_and_live_light_inputs(self):
        sidecars = {'playerlight.bin', *(f'spraychar{i:02d}.bin' for i in range(16))}
        for name in sidecars:
            self.assertTrue(HEADER.unpack_from(self.jobs[name]['block'])[5] & 1024, name)
        inline = {*(name for name in self.jobs if name.endswith('_chase.jgc') or name.startswith('race')), *(f'rival_wait{i}.jgc' for i in range(1, 4)),
                  *(f'recruitmouth{i:02d}.jgc' for i in range(16))}
        for name in inline:
            for mode in modes(self.jobs[name]):
                self.assertEqual(mode[8] & 9, 8, name)  # Source normals, no fixed light
                self.assertEqual(mode[9], 2, name)
        for name in ('chars.jgc', 'chars_compact.jgc', *sidecars, *inline,
                     *(f'spray{kind}{i:02d}.jgc' for kind in ('char','mesh') for i in range(16))):
            job = self.jobs[name]
            self.assertFalse(HEADER.unpack_from(job['block'])[5] & (2048 | 4096 | 8192), name)
            for mode in modes(job):
                self.assertFalse(mode[8] & (64 | 128 | 256), name)
                if name.startswith('spray'):
                    self.assertFalse(mode[8] & 1, name)


if __name__ == '__main__':
    unittest.main()
