"""Adjacent sign packing must preserve sampling, animation and alpha order."""
import os
from pathlib import Path
import struct
import sys
import unittest
import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parent))
from grind_sign_atlas import SignAtlas
from grind_sign_optimize import H, S, D, V
from prepare_grind_far_signs import texture_bank
from grind_far_surfaces import sampler
from grind_far_atlas import crop_texture, indexed


class GrindSignRunsTests(unittest.TestCase):
    def test_far_sign_crop_preserves_original_edge_color_and_horizontal_tiling(self):
        image = np.arange(8*16*4, dtype=np.uint16).reshape(8,16,4).astype(np.uint8)
        uv = np.array([[0., 0.], [2., 0.], [0., 1.]])
        packed, mapped, _ = crop_texture(image, uv, clamp_mask=1)
        points = np.array([[.94, .05, .01], [.49, .5, .01], [.02, .01, .97]])
        original = sampler(image.astype(float), points @ uv, 1)
        actual = sampler(np.asarray(packed).astype(float), (points @ mapped)/packed.size)
        np.testing.assert_allclose(actual, original, atol=1e-10)

    def test_later_run_can_duplicate_an_image_to_preserve_one_binding(self):
        def picture(first, count):
            rgba = np.array([[i, i//2, 255-i, 255] for i in range(first, first+count)], np.uint8)
            return Image.fromarray(rgba.reshape(1, count, 4), 'RGBA')
        a, b = picture(0, 100), picture(100, 156)
        rgba = np.asarray(picture(0, 100)).copy();rgba[:, :, 3] = 128
        c = Image.fromarray(rgba)
        atlas = SignAtlas()
        first = atlas.add_run([a, b])
        self.assertEqual(first[0][0], first[1][0])
        last = atlas.add_run([a, c])
        self.assertEqual(last[0][0], last[1][0])
        self.assertNotEqual(first[0][0], last[0][0])
        self.assertTrue(atlas.fits([a, c]))
        self.assertFalse(atlas.fits([a, b, c]))
        pages = atlas.finish()
        for place in (first[0], last[0]):
            page, x, y, w, h = place
            self.assertEqual(pages[page].crop((x, y, x+w, y+h)).tobytes(), a.tobytes())
        for page in atlas.finish():
            self.assertEqual(indexed(page)[1]['mean_error'], 0)

    @unittest.skipUnless(os.environ.get('JGR_TEST_GRIND_BASE_GSP') and
                         os.environ.get('JGR_TEST_GRIND_GSP') and os.environ.get('JGR_TEST_ASSETS'),
                         'Original/current GSP3 caches and prepared assets required')
    def test_real_cache_ordered_geometry_live_updates_and_texture_samples(self):
        images = [Path(os.environ[k]).read_bytes() for k in
                  ('JGR_TEST_GRIND_BASE_GSP', 'JGR_TEST_GRIND_GSP')]
        headers = [H.unpack_from(p) for p in images]
        original = (Path(os.environ['JGR_TEST_ASSETS'])/'grind_signs.jgc').read_bytes()
        jgc = struct.unpack_from('<4s17I', original)
        original_textures = texture_bank(original, jgc[13], jgc[6])
        banks, slots, draws, vertices, indices = [], [], [], [], []
        for image, h in zip(images, headers):
            self.assertEqual(h[1], 3)
            tail = struct.unpack_from('<4I', image, len(image)-16)
            banks.append(texture_bank(image, tail[2], tail[1]))
            slots.append([S.unpack_from(image, h[12]+i*S.size) for i in range(h[5])])
            draws.append([D.unpack_from(image, h[13]+i*D.size) for i in range(h[6])])
            vertices.append([V.unpack_from(image, h[15]+i*V.size) for i in range(h[8])])
            indices.append(struct.unpack_from('<%dH' % h[9], image, h[16]))
        a, b = headers
        self.assertEqual(a[3], b[3])  # original asset/lighting/placement binding
        self.assertEqual(a[7:12], b[7:12])
        for offset, count, stride in ((14, 7, 8), (17, 10, 40), (18, 11, 4)):
            self.assertEqual(images[0][a[offset]:a[offset]+a[count]*stride],
                             images[1][b[offset]:b[offset]+b[count]*stride])
        for x, y in zip(vertices[0], vertices[1]):
            self.assertEqual(x[2:], y[2:])  # colors and world XYZ, including frozen trim
        samples = np.array([[1, 0, 0], [0, 1, 0], [0, 0, 1], [1/3]*3,
                            [.2, .3, .5], [.7, .1, .2], [.03, .93, .04]])
        maximum = 0.; triangles = 0
        for si in range(62):
            sa, sb = slots[0][si], slots[1][si]
            self.assertEqual(sa[0], sb[0])
            self.assertEqual(sa[4:], sb[4:])
            if sa[0] == 0xffffffff:
                continue
            for pass_id in range(2):
                streams = []
                for n, s in enumerate((sa, sb)):
                    stream = []
                    for d in draws[n][s[1+pass_id]:s[2+pass_id]]:
                        ix = indices[n][d[1]:d[1]+d[3]]
                        texture = banks[n][d[4]&0x7fff] if d[4]&0x8000 else original_textures[d[4]]
                        for k in range(0, len(ix), 3):
                            vi = [i+d[0] for i in ix[k:k+3]]
                            uv = np.array([vertices[n][i][:2] for i in vi])
                            stream.append((vi, d[5], uv, texture))
                    streams.append(stream)
                self.assertEqual(len(streams[0]), len(streams[1]))
                for x, y in zip(*streams):
                    self.assertEqual(x[:2], y[:2])  # exact ordered triangles and all draw flags
                    if not si&1:
                        np.testing.assert_array_equal(x[2], y[2])
                        np.testing.assert_array_equal(x[3], y[3])
                    elif not x[1]&4:
                        error = float(np.abs(sampler(x[3], samples@x[2])-sampler(y[3], samples@y[2])).max())
                        maximum = max(maximum, error)
                        self.assertLess(error, .02)  # UV float rounding, in 0..255 color units
                    triangles += 1
        self.assertLess(b[6], a[6])
        print('Sign run checks passed: ordered_triangles=%d max_sample_error=%.6f draws=%d->%d' %
              (triangles, maximum, a[6], b[6]))


if __name__ == '__main__':
    unittest.main()
