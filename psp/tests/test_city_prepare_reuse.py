import os
import unittest
from psp.tests import test_render_batching as helper

class CityPrepareReuseTests(unittest.TestCase):
    fixture=helper.RenderBatchingTests.fixture
    def test_exact_view_world_changes_and_abandoned_preparation(self):
        if not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set JGR_TEST_ASSETS for converted city banks')
        self.fixture('stage_prepare_reuse',[f'stage{i}.jgs' for i in (1,2,3,5,6)],['psp/src/citysky.c'])
