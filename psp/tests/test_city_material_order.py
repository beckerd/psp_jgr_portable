import os
import unittest
from psp.tests import test_render_batching as helper

class CityMaterialTests(unittest.TestCase):
    fixture=helper.RenderBatchingTests.fixture
    def test_palette_packet_transitions(self):
        self.fixture('stage_palette_commands',[])
    def test_geometry_and_materials_with_real_city_banks(self):
        if not os.environ.get('JGR_TEST_ASSETS'):
            self.skipTest('Set JGR_TEST_ASSETS for converted city banks')
        self.fixture('stage_material_order',[f'stage{i}.jgs' for i in (1,2,3,5,6)],['psp/src/citysky.c'])
