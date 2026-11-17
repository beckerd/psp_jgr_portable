import os
import unittest
from psp.tests import test_render_batching as helper


class FarCityTests(unittest.TestCase):
    fixture = helper.RenderBatchingTests.fixture

    def test_geometry_materials_and_index_lifetime(self):
        if not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set JGR_TEST_ASSETS to the prepared cities')
        assets = ['stage6.jgs']
        if os.environ.get('JGR_TEST_CITY_VIEWS'):
            assets.append(os.environ['JGR_TEST_CITY_VIEWS'])
        self.fixture('stage_far_batch', assets)

    def test_ordered_alpha_depth_and_cache_boundaries(self):
        if not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set JGR_TEST_ASSETS to the prepared cities')
        assets = ['stage6.jgs']
        if os.environ.get('JGR_TEST_CITY_VIEWS'):
            assets.append(os.environ['JGR_TEST_CITY_VIEWS'])
        self.fixture('stage_ordered_batch', assets)
