import os
import unittest
from psp.tests import test_render_batching as helper

class CityPartialTests(unittest.TestCase):
    fixture=helper.RenderBatchingTests.fixture
    def test_real_banks_partial_plans_preserve_visible_geometry(self):
        if not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set JGR_TEST_ASSETS for converted city banks')
        self.fixture('stage_partial',[f'stage{i}.jgs' for i in (1,2,3,5,6)],['psp/src/citysky.c'])

    def test_partial_certificates_follow_moving_cameras(self):
        if not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set JGR_TEST_ASSETS for converted city banks')
        self.fixture('stage_partial_motion',[f'stage{i}.jgs' for i in (1,2,3)],['psp/src/citysky.c'])

    def test_current_view_fallback_limits_and_moving_geometry(self):
        if not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set JGR_TEST_ASSETS for converted city banks')
        self.fixture('stage_current_motion',[f'stage{i}.jgs' for i in (1,2,3,5,6)],['psp/src/citysky.c'])
