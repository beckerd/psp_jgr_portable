import os
import unittest
from psp.tests import test_render_batching as helper

class CityPlanTests(unittest.TestCase):
    fixture=helper.RenderBatchingTests.fixture
    def test_moving_cameras_and_cached_materials(self):
        if not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set JGR_TEST_ASSETS for converted city banks')
        self.fixture('stage_city_plan', ['stage1.jgs','stage2.jgs','stage3.jgs'],
                     ['psp/src/citysky.c'])
