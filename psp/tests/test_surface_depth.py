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
from stage_surface_depth_assets import coverage, STAGES


class SurfaceDepth(unittest.TestCase):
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
                    self.assertGreaterEqual(decal['coverage'], .999 if decal['roof'] else .999999)
            city = rows[1]
            roofs = [d for d in city['decals'] if d['roof']]
            self.assertEqual(len(roofs), 74)
            self.assertEqual(sum(d['far'] for d in roofs), 37)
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


if __name__ == '__main__':
    unittest.main()
