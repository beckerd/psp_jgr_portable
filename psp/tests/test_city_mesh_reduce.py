import unittest
from psp.tests import test_render_batching as helper

class CityMeshTests(unittest.TestCase):
    fixture = helper.legacy_city_fixture
    def test_loaded_banks_aliases_and_clip_bounds(self):
        self.fixture('stage_mesh_reduce',[f'stage{i}.jgs' for i in (1,2,3,5,6)],['psp/src/citysky.c'])
