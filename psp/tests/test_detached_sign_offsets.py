"""Standalone city posters: cross-object backing and near/far clearance."""
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class DetachedSignOffsets(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        assets = os.environ.get('JGR_TEST_ASSETS')
        if not assets:
            raise unittest.SkipTest('Set JGR_TEST_ASSETS to prepared city assets')
        cls.assets = Path(assets).resolve()

    def test_geometry_proof_matches_runtime_selection(self):
        with tempfile.TemporaryDirectory(prefix='jgr-detached-signs-') as directory:
            directory = Path(directory)
            subprocess.run([sys.executable, 'decompile/tools/detached_sign_offsets.py',
                str(self.assets), '--out', str(directory/'table.inc'),
                '--report', str(directory/'proof.json')], cwd=ROOT, check=True)
            self.assertEqual((directory/'table.inc').read_bytes(),
                             (ROOT/'psp/src/stage_detached_offset_data.inc').read_bytes())
            reports = json.loads((directory/'proof.json').read_text())
            self.assertEqual([len(r['panels']) for r in reports], [0, 0, 44, 0, 0])
            city = reports[2]
            posters = city['billboards']
            self.assertEqual([(p['batch'], p['vertex'], p['offset']) for p in posters],
                             [(1168, 0, 1.5), (1169, 0, 1.5), (1170, 0, 1.5),
                              (2262, 0, 1.75), (2262, 4, 1.75)])
            for p in posters:
                self.assertGreater(p['coverage_min'], .99999)
                low, high = p['before']
                if p['object'] == 404:
                    self.assertEqual(p['backing_batch'], 1169)
                    self.assertTrue(.668 < low <= high < .673)
                else:
                    self.assertEqual(p['backing_batch'], 1146)
                    self.assertTrue(.196 < low <= high < .198)
            strips = city['track_strips']
            self.assertEqual([(p['object'], p['batch'], p['occluder']) for p in strips],
                             [(874, 1771, 553), (875, 1772, 552), (876, 1773, 551)])
            for p in strips:
                self.assertEqual(p['offset'], .125)
                self.assertGreater(p['coverage_min'], .999)
                self.assertLess(p['edge_contact_area'], 2)
                self.assertTrue(.01 < p['gap'][0] <= p['gap'][1] < .02)
            self.assertEqual(city['key'], struct.unpack_from('<I',
                (self.assets/'stage3.jvo').read_bytes(), 12)[0])
            self.assertEqual(sum(p['offset'] == .5 for p in city['panels']), 41)
            self.assertEqual({p['batch'] for p in city['panels'] if p['offset'] == 2.25}, {1911, 1912})
            for p in city['panels']:
                self.assertGreaterEqual(p['coverage_min'], .967 if p['batch'] == 2259 else .995)
                self.assertGreaterEqual(p['gap'][0], .002)
                self.assertLessEqual(p['gap'][1], .5)
                self.assertTrue(p['sphere_bounds_preserved']['visibility_group'])
                self.assertEqual(len(p['triangles']), 2)
                self.assertEqual(len(p['vertices']), 4)
                for lod in p['backing_lods']:
                    if lod['after']:
                        self.assertGreaterEqual(lod['after'][0], .248)
            # Photographed purple and green posters have different source
            # owners from their building. Its coarse facade covers both
            # original quads; the corrected quads clear both LODs.
            for batch in (1540, 1542):
                poster = next(p for p in city['panels'] if p['batch'] == batch)
                self.assertEqual(poster['texture'], 146)
                self.assertEqual(poster['backing_source'], 163)
                self.assertEqual(poster['offset'], .5)
                self.assertEqual({r['far'] for r in poster['backing_lods']}, {False, True})
                self.assertTrue(any(r['far'] and r['before'][0] < -.1 for r in poster['backing_lods']))
                self.assertGreater(min(r['after'][0] for r in poster['backing_lods']), .28)
            # The billiards valance is in front of a solid patch of the
            # building's cutout atlas and has an authored edge overhang.
            valance = next(p for p in city['panels'] if p['batch'] == 2259)
            self.assertEqual((valance['object'], valance['texture'], valance['offset']), (1292, 10, 1.0))
            self.assertEqual(valance['backing_triangles'], [[390, 1146, 46], [390, 1146, 47]])
            self.assertTrue(.967 < valance['coverage_min'] < .968)
            self.assertTrue(all(1.116 < r['after'][0] < 1.119 for r in valance['backing_lods']))
            # Do not push a rear placard through an unrelated overlapping
            # sign. This is a layered arrangement, not a wall-backed poster.
            self.assertEqual([(p['batch'], p['reasons']) for p in city['rejected']],
                             [(1977, ['unrelated foreground surface would be approached'])])

    def test_real_vertices_materials_bounds_and_reload(self):
        with tempfile.TemporaryDirectory(prefix='jgr-detached-runtime-') as directory:
            exe = Path(directory)/'test'
            subprocess.run(['cc', '-std=c11', '-O1', '-g', '-fsanitize=address,undefined',
                '-fno-sanitize-recover=all', '-DJGR_TEST_DETACHED_OFFSETS=1',
                '-Ipsp/tests/render_stubs', '-Ipsp/src', 'psp/tests/sign_offsets.c',
                '-lm', '-o', str(exe)], cwd=ROOT, check=True)
            subprocess.run([str(exe), str(self.assets/'stage3.jgs'), str(self.assets/'stage3.jvo')],
                           check=True, timeout=60)

    def test_cutout_backing_must_be_opaque(self):
        sys.path.insert(0, str(ROOT/'decompile/tools'))
        try:
            from detached_sign_offsets import opaque_benten_back
            from stage_visibility_assets import load
        finally:
            sys.path.pop(0)
        bank = self.assets/'stage3.jgs'
        data, _, batches, _, indices = load(bank)
        vo, io = batches[1146][:2]
        faces = vo+indices[io+46*3:io+48*3].reshape(2, 3)
        self.assertTrue(opaque_benten_back(bank, data, faces))
        altered = bytearray(data)
        vertex_data = struct.unpack_from('<I', data, 36)[0]
        altered[vertex_data+24*int(faces[0, 0])+11] = 0
        self.assertFalse(opaque_benten_back(bank, altered, faces))
        texture_directory = struct.unpack_from('<I', data, 24)[0]
        palette = struct.unpack_from('<I', data, texture_directory+16*175+8)[0]
        altered = bytearray(data)
        altered[palette+3:palette+1024:4] = bytes(256)
        self.assertFalse(opaque_benten_back(bank, altered, faces))


if __name__ == '__main__':
    unittest.main()
