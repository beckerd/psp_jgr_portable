"""Exercise prepared native city/light banks through the actual renderer."""
import os
import unittest
from psp.tests import test_render_batching as helper


class AuthoredMeshTests(unittest.TestCase):
    fixture = helper.RenderBatchingTests.fixture

    @unittest.skipUnless(os.environ.get('JGR_TEST_ASSETS'), 'Fresh prepared banks required')
    def test_prepared_banks_skip_reconstruction_and_clip_safely(self):
        self.fixture('stage_authored_mesh',
                     [*[f'stage{i}.jgs' for i in (1, 2, 3, 5, 6)], 'grind_lights.jgs'],
                     ['psp/src/citysky.c'], ['-include', 'psp/src/runtime_optimizations.h'])
