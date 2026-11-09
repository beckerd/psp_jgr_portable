"""Actual paint/backing intersections, including alternate city meshes."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class GraffitiBackingAudit(unittest.TestCase):
    def test_all_reviewed_backings_and_preserved_occluders(self):
        assets = os.environ.get('JGR_TEST_ASSETS')
        if not assets:
            self.skipTest('Set JGR_TEST_ASSETS to prepared city assets')
        sys.path.insert(0, str(ROOT/'decompile/tools'))
        from graffiti_backing_audit import city_surfaces, inspect_paint, verify_review
        from graffiti_surface_audit import paint_rows, selections, STAGES
        assets = Path(assets).resolve()
        review = json.loads((ROOT/'decompile/tools/graffiti_backing_review.json').read_text())
        sets, offset = selections();cities = [];regressions = 0
        with tempfile.TemporaryDirectory(prefix='jgr-backing-') as directory:
            tmp = Path(directory);exe = tmp/'dump'
            strip = '-Wl,-dead_strip' if sys.platform == 'darwin' else '-Wl,--gc-sections'
            subprocess.run(['cc', '-std=c11', '-O1', '-g', '-ffp-contract=off',
                            '-ffunction-sections', '-fdata-sections', '-fsanitize=address,undefined',
                            '-fno-sanitize-recover=all', '-DJGR_PORTABLE_ASSETS=1', '-DJGR_DIAGNOSTICS=0',
                            '-Ipsp/tests/render_stubs', '-Ipsp/tests/stubs', '-Ipsp/src',
                            'psp/tests/citytags_surface_dump.c', 'psp/src/charpose.c',
                            'psp/src/object_graffiti.c', strip, '-lm', '-o', str(exe)], cwd=ROOT, check=True)
            for stage in STAGES:
                dump = tmp/f'paint{stage}.bin'
                subprocess.run([str(exe), str(assets/f'walltags{stage}.bin'), str(dump)], check=True)
                rows = paint_rows(dump)
                surfaces = city_surfaces(assets/f'stage{stage}.jgs', sets[stage], offset)
                cities.append(dict(stage=stage, rows=[inspect_paint(row, surfaces) for row in rows]))
                for fix in review['offsets']:
                    if fix['stage'] != stage:
                        continue
                    # Removing the production correction must reproduce a
                    # real backing conflict, not just differ from a constant.
                    raw = dict(rows[fix['ordinal']]);raw['adjusted'] = raw['original']
                    old = inspect_paint(raw, surfaces)
                    if fix.get('precision_clearance'):
                        gaps = [s['minimum'] for s in old['surfaces'] if s['batch'] in fix['batches']]
                        self.assertTrue(gaps and 0 < min(gaps) < .15, fix)
                    else:
                        self.assertTrue(any(s['batch'] in fix['batches'] and s['negative_faces']
                                            for s in old['surfaces']), fix)
                    regressions += 1
        self.assertEqual(sum(len(c['rows']) for c in cities), 302)
        self.assertEqual(regressions, 26)
        errors = verify_review(dict(cities=cities), review)
        self.assertEqual(errors, [])
        self.assertEqual(len(review['reviewed_candidates']), 55)
        print('All 302 city targets checked against actual surfaces; 26 backing/clearance regressions '
              'reproduced and cleared; foreground/curved-surface occlusion preserved')


if __name__ == '__main__':
    unittest.main()
