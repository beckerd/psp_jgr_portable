"""Character-only offline shading, including mixed character/vehicle banks."""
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

    def test_characters_keep_their_bake_in_mixed_banks(self):
        for name in ('chars.jgc', 'chars_compact.jgc', 'playerlight.bin'):
            rows = modes(self.jobs[name])
            for i in range(len(rows)):
                with self.subTest(asset=name, model=i):
                    # Pure vehicles share the cast bank with people.
                    self.assertEqual(bool(rows[i][8] & 1), i not in (26, 29, 35, 36, 37))
        burning = modes(self.jobs['burning.jgc'])
        self.assertTrue(all(row[8] & 1 for row in burning[:2]))
        self.assertTrue(all(not row[8] & 1 for row in burning[2:]))
        for city in (1, 2, 3, 5):
            self.assertTrue(all(row[8] & 1 for row in modes(self.jobs[f'people{city}.jgc'])))

    def test_authored_runtime_lighting_and_character_palettes_remain(self):
        for i in range(35):
            rows = modes(self.jobs[f'movie{i:02d}.jgc'])
            self.assertTrue(all(row[9] in (1, 2) for row in rows))
        for i in range(16):
            row = modes(self.jobs[f'spraychar{i:02d}.jgc'])[0]
            self.assertEqual(row[8] & 65, 65)


if __name__ == '__main__':
    unittest.main()
