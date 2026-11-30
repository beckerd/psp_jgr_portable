import unittest
from psp.tests import test_render_batching as helper


class WaterMeshTests(unittest.TestCase):
    fixture = helper.legacy_city_fixture

    def test_existing_bank_restoration_and_moving_camera_clipping(self):
        self.fixture('stage_water_mesh', ['stage2.jgs'])

    def test_gameplay_optimizations_and_partial_plans(self):
        self.fixture('stage_water_mesh', ['stage2.jgs'],
                     defines=['-include', 'psp/src/runtime_optimizations.h'])
