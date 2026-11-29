"""Run the real route, ticket ownership, mode changes and report writer."""
from pathlib import Path
import unittest

from psp.tests import test_geometry_probe as host
from psp.tests.test_savings_probe import STUBS


class GrindTourTests(unittest.TestCase):
    compile_run = host.GeometryProbeTests.compile_run

    def test_route_reports_measured_presentations(self):
        self.compile_run(Path(__file__).with_name('grind_tour_route.c').read_text(),
                         [(name, '#pragma once\n' + body) for name, body in STUBS])

    def test_texture_tour_repeats_each_matched_geometry_trial(self):
        self.compile_run(Path(__file__).with_name('grind_texture_tour.c').read_text(),
                         [(name, '#pragma once\n' + body) for name, body in STUBS])
