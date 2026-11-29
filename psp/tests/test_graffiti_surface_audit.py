"""Preserve sign/paint gaps and clear both construction-fence LODs."""
import os
import json
from pathlib import Path
import sys
import unittest
import numpy as np

ROOT = Path(__file__).resolve().parents[2]


class GraffitiSurfaceAudit(unittest.TestCase):
    def test_depth_order_and_nonoverlapping_surfaces(self):
        sys.path.insert(0, str(ROOT/'decompile/tools'))
        from graffiti_surface_audit import overlap_gap
        surface = np.array([[0., 0., 0.], [10., 0., 0.], [0., 10., 0.]])
        for axis in range(3):
            s = np.roll(surface, axis, axis=1)
            n = np.roll([0., 0., 1.], axis)
            paint = s+n*.05
            self.assertTrue(np.allclose(overlap_gap(paint, s, n)[:2], [.05, .05]))
            self.assertTrue(np.allclose(overlap_gap(paint, s+n*.25, n)[:2], [-.2, -.2]))
            self.assertTrue(np.allclose(overlap_gap(paint+n*.25, s+n*.25, n)[:2], [.05, .05]))
            tangent = np.roll([1., 0., 0.], axis)
            self.assertIsNone(overlap_gap(paint+tangent*50, s, n))
            self.assertIsNone(overlap_gap(paint+tangent*10, s, n))

    def test_gap_uses_only_overlapping_polygon(self):
        sys.path.insert(0, str(ROOT/'decompile/tools'))
        from graffiti_surface_audit import overlap_gap
        paint = np.array([[-10., 0., -1.], [10., 0., 1.], [0., 10., 0.]])
        sign = np.array([[1., 0., 0.], [3., 0., 0.], [1., 2., 0.]])
        self.assertTrue(np.allclose(overlap_gap(paint, sign, np.array([0., 0., 1.]))[:2], [.1, .3]))

    def test_sloped_backing_intersection_and_clearance(self):
        sys.path.insert(0, str(ROOT/'decompile/tools'))
        from graffiti_surface_audit import backing_gap
        paint = np.array([[0., 0., .05], [10., 0., .05], [0., 10., .05]])
        trim = np.array([[0., 0., -.5], [10., 0., 1.], [0., 10., -.5]])
        for axis in range(3):
            p, s = np.roll(paint, axis, axis=1), np.roll(trim, axis, axis=1)
            n = np.roll([0., 0., 1.], axis)
            # A parallel-only check misses this sloping trim.
            self.assertTrue(np.allclose(backing_gap(p, s, n)[:2], [-.95, .55]))
            self.assertTrue(np.allclose(backing_gap(p+n*1.25, s, n)[:2], [.30, 1.80]))
            self.assertTrue(np.allclose(backing_gap(p, s[::-1], n)[:2], [-.95, .55]))
            self.assertIsNone(backing_gap(p+np.roll([50., 0., 0.], axis), s, n))
            self.assertIsNone(backing_gap(p, np.array([s[0], s[0], s[0]]), n))

    def test_all_city_paint_layers_follow_shifted_surfaces(self):
        assets = os.environ.get('JGR_TEST_ASSETS')
        if not assets:
            self.skipTest('Set JGR_TEST_ASSETS to prepared city assets')
        sys.path.insert(0, str(ROOT/'decompile/tools'))
        from graffiti_surface_audit import audit
        report = audit(Path(assets).resolve())
        self.assertEqual(report['targets'], 302)
        self.assertEqual(report['conflicts'], [])
        self.assertEqual(report['misaligned'], [])
        # Existing parked-bus corrections are independent of city sign faces.
        buses = {(1, 2, 0), (1, 2, 1), (1, 2, 2), (1, 2, 11), (1, 2, 13)}
        reviewed = json.loads((ROOT/'decompile/tools/graffiti_backing_review.json').read_text())
        offsets = {(r['stage'], r['chain'], r['index']): r['offset'] for r in reviewed['offsets']}
        moved = 0
        for city in report['cities']:
            for row in city['rows']:
                length = sum(x*x for x in row['translation'])**.5
                self.assertLess(row['translation_error'], .0005)
                if length > .001:
                    moved += 1
                    backing = row.get('backing_clearance')
                    if backing:
                        self.assertEqual((city['stage'], row['chain'], row['index']), (1, 3, 17))
                        self.assertAlmostEqual(length, 1.25, delta=.0005)
                        self.assertLess(backing['original_minimum'], -.94)
                        self.assertGreater(backing['current_minimum'], .30)
                        self.assertEqual({s['far'] for s in backing['surfaces']}, {False, True})
                        bad = {s['batch'] for s in backing['surfaces'] if s['original_gap'][0] < 0}
                        self.assertEqual(bad, {366, 3100})
                        for surface in backing['surfaces']:
                            self.assertGreater(surface['current_gap'][0], backing['minimum_required'])
                            self.assertTrue(np.allclose(np.array(surface['current_gap'])-
                                                       surface['original_gap'], 1.25, atol=.0005))
                    elif (city['stage'], row['chain'], row['index']) in offsets:
                        self.assertAlmostEqual(length, offsets[city['stage'], row['chain'], row['index']], delta=.0005)
                    elif city['stage'] == 3 and row['chain'] == 1 and row['index'] in (14, 20):
                        self.assertAlmostEqual(length, .5, delta=.0005)
                        self.assertTrue(row['shifted_signs'])
                    elif (city['stage'], row['chain'], row['index']) == (3, 2, 8):
                        self.assertAlmostEqual(length, 2.75, delta=.0005)
                        self.assertEqual({s['batch'] for s in row['shifted_signs']}, {1168, 1170})
                        for surface in row['shifted_signs']:
                            self.assertGreater(surface['current_gap'][0], 1.14)
                    elif (city['stage'], row['chain'], row['index']) == (3, 4, 4):
                        self.assertAlmostEqual(length, 2.25, delta=.0005)
                        self.assertEqual([(s['batch'], s['index']) for s in row['shifted_signs']], [(999, 6)])
                        gap = row['shifted_signs'][0]['current_gap']
                        self.assertTrue(np.allclose(gap, [.47055, .64629], atol=.0005))
                    else:
                        self.assertAlmostEqual(length, report['offset'], delta=.0005)
                        self.assertTrue(row['shifted_signs'] or
                                        (city['stage'], row['chain'], row['index']) in buses)
                else:
                    self.assertEqual(row['translation'], [0., 0., 0.])
        self.assertEqual(moved, 55)
        benten = next(c for c in report['cities'] if c['stage'] == 3)
        added = {(1, 7), (1, 8), (1, 12), (2, 8), (3, 4), (4, 4), (4, 5)}
        corrected = [r for r in benten['rows'] if (r['chain'], r['index']) in added]
        self.assertEqual(len(corrected), 7)
        for row in corrected:
            self.assertTrue(row['shifted_signs'])
            for surface in row['shifted_signs']:
                self.assertGreater(surface['current_gap'][0], 0.)
                extra = {(2, 8): 1., (4, 4): .25}.get((row['chain'], row['index']), 0.)
                self.assertTrue(np.allclose(np.array(surface['original_gap'])+extra,
                                            surface['current_gap'], atol=.002))


if __name__ == '__main__':
    unittest.main()
