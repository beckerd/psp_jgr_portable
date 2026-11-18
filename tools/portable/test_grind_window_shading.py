import struct
import unittest
from pathlib import Path
import sys

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
from grind_window_shading import VERTEX, bake_window_backings


class WindowShadingTests(unittest.TestCase):
    def bake(self, image, flags=0, owners=(2,)):
        objects = [[0, 0, 0, 1, 0, 1, kind, 1] for kind in owners]
        batches = [[0, 0, 4, 6, 130, flags]]
        indices = struct.pack('<6H', 0, 1, 2, 0, 2, 3)
        uvs = [(0, 0), (1, 0), (1, 1), (0, 1)]
        vertices = bytearray().join(VERTEX.pack(u, v, 0xa0cc8040, u, v, 3) for u, v in uvs)
        old = bytes(vertices)
        report = bake_window_backings(objects, batches, vertices, indices, [None] * 130 + [image])
        self.assertEqual(vertices[:len(old)], old)
        return report['batches'], batches[0], vertices[len(old):]

    def test_flat_colour_preserves_authored_modulation_geometry_and_alpha(self):
        image = np.full((32, 32, 4), [128, 64, 255, 255], dtype=np.uint8)
        changes, batch, packed = self.bake(image)
        self.assertEqual(batch, [4, 0, 4, 6, 130, 4])
        self.assertEqual(changes[0]['source_vertex_offset'], 0)
        for u, v, rgba, x, y, z in VERTEX.iter_unpack(packed):
            self.assertEqual((x, y, z), (u, v, 3))
            self.assertEqual(rgba, 0xa0cc2020)

    def test_detailed_textures_transparency_and_shared_geometry(self):
        image = np.full((32, 32, 4), 255, dtype=np.uint8)
        image[:, ::2, :3] = 0
        self.assertFalse(self.bake(image)[0])
        image[:, :, :3] = 120
        for flags, owners in [(1, (2,)), (16, (2,)), (0, (0,)), (0, (0, 2))]:
            self.assertFalse(self.bake(image, flags, owners)[0])
        image[0, 0, 3] = 254
        self.assertFalse(self.bake(image)[0])


if __name__ == '__main__':
    unittest.main()
