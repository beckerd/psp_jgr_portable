"""Current-bank depth calibration and near/far roof corrections."""
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
import numpy as np

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT/'decompile/tools'))
from stage_surface_depth_assets import calibrate, coverage, grind_foreign_window_blockers, GRIND_DECAL_KEYS, STAGES
from stage_visibility_assets import load


class SurfaceDepth(unittest.TestCase):
    def test_neighboring_wall_can_cover_a_window_at_either_lod(self):
        front = np.array([[0., 0., 0.], [8., 0., 0.], [0., 8., 0.]])
        wall = front[::-1] + [0., 0., .4]
        faces = [front, wall, wall, wall, wall+[0., 0., 2.], wall+[12., 0., 0.],
                 wall[::-1], wall-[0., 0., .8], wall]
        placements = [0, 1, 1, 0, 2, 3, 4, 5, 6]
        objects = [(0, 0, 0, 0, i, 1, 2 if i == 2 else 0, owner)
                   for i, owner in enumerate(placements)]
        batches = [(i*3, 0, 3, 3, 0, int(i in (0, 8))) for i in range(len(faces))]
        blockers = grind_foreign_window_blockers(objects, batches, np.concatenate(faces),
                                                 np.arange(3), {(0, 0)})
        self.assertEqual(blockers, {(0, 0): (1, 2)})

    def test_backing_and_bounded_roof_edge_overhang(self):
        backing = np.array([[[0., 0., 0.], [100., 0., 0.], [0., 100., 0.]]])
        paint = backing[0] + [0, 0, .08]
        self.assertTrue(coverage(paint, backing)[0])
        self.assertFalse(coverage(paint-[0, 0, .16], backing)[0])
        self.assertFalse(coverage(paint+[0, 0, 1.], backing)[0])
        # An authored sub-pixel edge overhang is allowed only for roof strips.
        edge = paint + [.01, 0, 0]
        self.assertFalse(coverage(edge, backing)[0])
        self.assertTrue(coverage(edge, backing, .001)[0])
        self.assertFalse(coverage(paint+[1., 0, 0], backing, .001)[0])

    def assets(self):
        path = os.environ.get('JGR_TEST_ASSETS')
        if not path:
            self.skipTest('Set JGR_TEST_ASSETS to prepared city assets')
        return Path(path).resolve()

    def test_generated_tables_match_current_geometry_and_backing(self):
        assets = self.assets()
        with tempfile.TemporaryDirectory(prefix='jgr-depth-') as directory:
            out = Path(directory)
            subprocess.run([sys.executable, 'decompile/tools/stage_surface_depth_assets.py',
                str(assets), '--out', str(out), '--report', str(out/'proof.json')], cwd=ROOT, check=True)
            for name in ('stage_depth_data.inc', 'stage_shadow_offset_data.inc'):
                self.assertEqual((out/name).read_bytes(), (ROOT/'psp/src'/name).read_bytes())
            rows = json.loads((out/'proof.json').read_text())
            self.assertEqual([r['stage'] for r in rows], list(STAGES))
            for row in rows:
                key = struct.unpack_from('<I', (assets/f'stage{row["stage"]}.jvo').read_bytes(), 12)[0]
                self.assertEqual(row['key'], key)
                for decal in row['decals']:
                    self.assertGreaterEqual(decal['gap'][0], .002)
                    self.assertLessEqual(decal['gap'][1], .5)
                    threshold = .999999
                    if decal['roof']:
                        threshold = .99 if decal['triangles'] == 2 else .999
                    self.assertGreaterEqual(decal['coverage'], threshold)
            city = rows[1]
            roofs = [d for d in city['decals'] if d['roof']]
            self.assertEqual(len(roofs), 90)
            self.assertEqual(sum(d['far'] for d in roofs), 45)
            self.assertEqual({d['object'] for d in roofs if d['triangles'] == 2},
                             set(range(225, 233)) | set(range(1260, 1268)))
            self.assertEqual(len(city['shifts']), 148)
            self.assertEqual({d['source'] for d in roofs if d['far']},
                             {d['source'] for d in roofs if not d['far']})

    def test_actual_roof_vertices_aliases_and_bounds(self):
        assets = self.assets()
        with tempfile.TemporaryDirectory(prefix='jgr-roof-') as directory:
            exe = Path(directory)/'test'
            subprocess.run(['cc', '-std=c11', '-O1', '-g', '-fsanitize=address,undefined',
                '-fno-sanitize-recover=all', '-DJGR_TEST_SHADOW_OFFSETS=1',
                '-Ipsp/tests/render_stubs', '-Ipsp/src', 'psp/tests/sign_offsets.c',
                '-lm', '-o', str(exe)], cwd=ROOT, check=True)
            subprocess.run([str(exe), str(assets/'stage2.jgs'), str(assets/'stage2.jvo')], check=True, timeout=60)

    def test_grind_window_depth_layers_in_both_models(self):
        assets = self.assets()
        _, objects, batches, vertices, indices = load(assets/'stage6.jgs')
        if struct.unpack_from('<I', (assets/'stage6.jrs').read_bytes(), 28)[0] != 0xbcc41b89:
            self.skipTest('This window layout belongs to the 132-texture Grind bank')

        def triangles(batch):
            vo, io, _, count, _, _ = batches[batch]
            return vertices[vo+indices[io:io+count].reshape(-1, 3)]

        # These source models put reflective backings in the same object
        # or a sibling object of the same placement and detail level.
        for near, far, near_faces, far_faces in (
            (102, 1112, 2, 2), (417, 1357, 6, 4), (432, 1367, 6, 4),
            (442, 1374, 8, 8), (449, 1380, 6, 6),
        ):
            owners = []
            for batch, lod, expected in ((near, 0, near_faces), (far, 2, far_faces)):
                self.assertEqual(batches[batch][4:], (34, 1))
                obj = next(o for o in objects if o[4] <= batch < o[4]+o[5])
                self.assertEqual(obj[6]&2, lod)
                owners.append(obj[7])
                support = np.concatenate([
                    triangles(b) for o in objects if o[7] == obj[7] and o[6]&2 == lod
                    for b in range(o[4], o[4]+o[5])
                    if batches[b][4] in (21, 22, 23) and not batches[b][5]&1
                ])
                proofs = [coverage(t, support) for t in triangles(batch)]
                facing = [(gap, area) for _, gap, area in proofs if area > .90]
                self.assertEqual(len(facing), expected, batch)
                for gap, _ in facing:
                    self.assertGreater(gap[0], .10)
                    self.assertLessEqual(gap[1], .5)
            self.assertEqual(owners[0], owners[1])

    def test_grind_optional_city_has_same_proven_decals(self):
        package = os.environ.get('JGR_TEST_FAR_PACKAGE')
        if not package:
            self.skipTest('Set JGR_TEST_FAR_PACKAGE to the prepared Grind package')
        banks = (self.assets()/'stage6.jgs', Path(package)/'city/stage6.jgs')
        for bank in banks:
            row = calibrate(bank, 6)
            self.assertIn(row['key'], GRIND_DECAL_KEYS)
            self.assertEqual(row['batches'], 1795)
            self.assertEqual([(d['batch'], d['source'], d['triangles']) for d in row['decals']],
                             [(1564, 67, 4), (1580, 68, 4), (1596, 69, 4)])
            for decal in row['decals']:
                self.assertGreaterEqual(decal['coverage'], .999999)
                self.assertGreater(decal['gap'][0], .002)
                self.assertLess(decal['gap'][1], .5)

    def test_warehouse_overlap_both_models(self):
        bank = self.assets()/'stage2.jgs'
        data, objects, batches, vertices, indices = load(bank)
        uv = np.ndarray((len(vertices), 2), dtype='<f4', buffer=data,
                        offset=struct.unpack_from('<I', data, 36)[0], strides=(24, 4))

        def geometry(batch):
            vo, io, nv, ni, _, _ = batches[batch]
            return vertices[vo:vo+nv], indices[io:io+ni]

        # These are the same two static placements in each LOD. At the
        # intersecting strip's Z, both side walls span the entire strip height.
        # Its left edge is inside the warehouse, its right edge is outside.
        for near, neighbor, painted, strip_id, end_id in [
                (True, 231, 232, 1209, 1207), (False, 1266, 1267, 3513, 3508)]:
            self.assertEqual(objects[neighbor][7], objects[231][7])
            self.assertEqual(objects[painted][7], objects[232][7])
            self.assertIn(end_id, range(objects[neighbor][4], sum(objects[neighbor][4:6])))
            self.assertIn(strip_id, range(objects[painted][4], sum(objects[painted][4:6])))
            strip, strip_ix = geometry(strip_id)
            ends, _ = geometry(end_id)
            np.testing.assert_array_equal(strip_ix, [0, 1, 2, 3, 1, 0])
            np.testing.assert_array_equal(strip[[0, 2], 1:], strip[[3, 1], 1:])
            strip_uv = uv[batches[strip_id][0]:][:4]
            np.testing.assert_array_equal(strip_uv[[0, 2], 1], strip_uv[[3, 1], 1])
            self.assertEqual(np.ptp(strip[:, 2]), 0)
            self.assertEqual(batches[strip_id][4:], (80, 1) if near else (0, 5))
            x, y, z = strip.T
            seam = ends[0, 0]
            self.assertLess(ends[4, 0], x.min())
            self.assertAlmostEqual((seam-x.min())/np.ptp(x), 89/104, places=6)
            self.assertGreater(x.max(), seam)
            for side in (ends[:4], ends[4:]):
                self.assertEqual(np.ptp(side[:, 0]), 0)
                edges = sorted(set(side[:, 2]))
                self.assertEqual(len(edges), 2)
                self.assertLess(edges[0], z[0])
                self.assertLess(z[0], edges[1])
                tops = [max(side[side[:, 2] == edge, 1]) for edge in edges]
                self.assertLess(min(side[:, 1]), min(y))
                self.assertGreater(np.interp(z[0], edges, tops), max(y))
            # Both end caps meet the side walls at exactly their four corners.
            caps, _ = geometry(end_id-1)
            self.assertEqual(set(map(tuple, caps)), set(map(tuple, ends)))


if __name__ == '__main__':
    unittest.main()
