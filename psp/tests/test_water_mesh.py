import os
import unittest
from psp.tests import test_render_batching as helper


class WaterMeshTests(unittest.TestCase):
    fixture = helper.RenderBatchingTests.fixture

    def test_existing_bank_restoration_and_moving_camera_clipping(self):
        if not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set JGR_TEST_ASSETS for the prepared Kogane city bank')
        self.fixture('stage_water_mesh', ['stage2.jgs'])

    def test_gameplay_optimizations_and_partial_plans(self):
        if not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set JGR_TEST_ASSETS for the prepared Kogane city bank')
        self.fixture('stage_water_mesh', ['stage2.jgs'],
                     defines=['-include', 'psp/src/runtime_optimizations.h'])
