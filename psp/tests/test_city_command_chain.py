import os
import unittest
from psp.tests import test_render_batching as helper

class CityChainTests(unittest.TestCase):
    fixture=helper.RenderBatchingTests.fixture
    def test_real_banks_cache_lifetime_and_command_equivalence(self):
        if not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set JGR_TEST_ASSETS for converted city banks')
        self.fixture('stage_command_chain',[f'stage{i}.jgs' for i in (1,2,3,5,6)],['psp/src/citysky.c'],
                     ['-DJGR_FPS_LOGGING=1'])
