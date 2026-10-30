from pathlib import Path
import unittest
from psp.tests import test_geometry_probe as helper


class CityPlanCacheTests(unittest.TestCase):
    compile_run = helper.GeometryProbeTests.compile_run

    def test_shared_view_lifetime_span_overflow_and_generation_wrap(self):
        source = Path(__file__).with_name('city_plan_cache.c').read_text()
        self.compile_run(source)
