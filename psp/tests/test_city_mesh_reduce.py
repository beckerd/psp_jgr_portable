import os
import unittest
from psp.tests import test_render_batching as helper

class CityMeshTests(unittest.TestCase):
    fixture=helper.RenderBatchingTests.fixture
    def test_loaded_banks_aliases_and_clip_bounds(self):
        if not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set JGR_TEST_ASSETS for converted city banks')
        self.fixture('stage_mesh_reduce',[f'stage{i}.jgs' for i in (1,2,3,5,6)],['psp/src/citysky.c'])
