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
            self.assertEqual([len(r['panels']) for r in reports], [0, 0, 43, 0, 0])
            city = reports[2]
            self.assertEqual(city['key'], struct.unpack_from('<I',
                (self.assets/'stage3.jvo').read_bytes(), 12)[0])
            self.assertEqual(sum(p['offset'] == .5 for p in city['panels']), 41)
            self.assertEqual({p['batch'] for p in city['panels'] if p['offset'] == 2.25}, {1911, 1912})
            for p in city['panels']:
                self.assertGreaterEqual(p['coverage_min'], .995)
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


if __name__ == '__main__':
    unittest.main()
