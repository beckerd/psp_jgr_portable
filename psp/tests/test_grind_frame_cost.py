"""Exercise the ordinary-play Grind Square diagnostic through submit and present."""
from pathlib import Path
import unittest

from psp.tests import test_geometry_probe as host
from psp.tests.test_savings_probe import STUBS


class GrindFrameCostTests(unittest.TestCase):
    compile_run = host.GeometryProbeTests.compile_run

    def test_capture_and_accounting(self):
        source = Path(__file__).with_name('grind_frame_cost.c').read_text()
        includes = [(name, '#pragma once\n' + body) for name, body in STUBS]
        self.compile_run(source, includes)


if __name__ == '__main__':
    unittest.main()
