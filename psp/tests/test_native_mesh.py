import unittest
from psp.tests import test_render_batching as helper


class NativeMeshTests(unittest.TestCase):
    fixture = helper.legacy_city_fixture

    def test_all_stages_existing_banks_and_moving_cameras(self):
        self.fixture('stage_native_mesh', [f'stage{i}.jgs' for i in (1, 2, 3, 5, 6)],
                     ['psp/src/citysky.c'])

    def test_gameplay_optimizations(self):
        self.fixture('stage_native_mesh', [f'stage{i}.jgs' for i in (1, 2, 3, 5, 6)],
                     ['psp/src/citysky.c'], ['-include', 'psp/src/runtime_optimizations.h'])

    def test_complete_city_and_light_restoration(self):
        self.fixture('stage_native_mesh_all',
                     [*[f'stage{i}.jgs' for i in (1, 2, 3, 5, 6)], 'grind_lights.jgs'],
                     ['psp/src/citysky.c'])

    def test_complete_gameplay_restoration(self):
        self.fixture('stage_native_mesh_all',
                     [*[f'stage{i}.jgs' for i in (1, 2, 3, 5, 6)], 'grind_lights.jgs'],
                     ['psp/src/citysky.c'], ['-include', 'psp/src/runtime_optimizations.h'])
