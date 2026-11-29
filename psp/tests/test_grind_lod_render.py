"""Render-only authored LOD trials with actual prepared Grind assets."""
import os
import unittest
from psp.tests import test_render_batching as rendering

FLAGS = ['-DJGR_SAVINGS_PROBE=1', '-DJGR_GRIND_PROBE=1', '-DJGR_GRIND_FOCUS=1',
         '-DJGR_GRIND_LOD_TRIALS=1', '-DJGR_DIAGNOSTICS=0', '-DJGR_FPS_LOGGING=1']


class GrindLodRenderTests(unittest.TestCase):
    fixture = rendering.RenderBatchingTests.fixture

    def test_indexed_ad_mips(self):
        self.fixture('indexed_art_mips', [])

    @unittest.skipUnless(os.environ.get('JGR_TEST_ASSETS'), 'prepared Grind assets required')
    def test_grind_me_transport_and_current_pose_submission(self):
        for mode in (1, 2):
            with self.subTest(transport=mode):
                self.fixture('grind_me_transport', ['grind_signs.jgc', 'grind_signs.bin', 'grind_lifts.jgc','grind_lights.jgs'],
                             ['psp/src/charpose.c', 'psp/src/ped_render_job.c'],
                             FLAGS + ['-DJGR_GRIND_VIEW_TRIALS=1', '-DJGR_GRIND_ME_TRIALS=1',
                                      '-DJGR_GRIND_ME_CADENCE_TRIALS=1', f'-DJGR_TEST_GRIND_ME={mode}'])

    @unittest.skipUnless(os.environ.get('JGR_TEST_ASSETS'), 'prepared Grind assets required')
    def test_current_view_sign_freeze_and_placement_control(self):
        self.fixture('grind_components', ['grind_signs.jgc', 'grind_signs.bin', 'grind_lifts.jgc'],
                     ['psp/src/charpose.c', 'psp/src/ped_render_job.c'],
                     FLAGS + ['-DJGR_GRIND_VIEW_TRIALS=1'])

    @unittest.skipUnless(os.environ.get('JGR_TEST_ASSETS') and os.environ.get('JGR_TEST_CITY_VIEWS'),
                         'prepared city and saved camera views required')
    def test_current_view_lod_only_changes_buildings(self):
        self.fixture('stage_lod_trials', ['stage6.jgs', os.environ['JGR_TEST_CITY_VIEWS']],
                     defines=FLAGS + ['-DJGR_GRIND_VIEW_TRIALS=1'])

    @unittest.skipUnless(os.environ.get('JGR_TEST_ASSETS') and os.environ.get('JGR_TEST_CITY_VIEWS'),
                         'prepared city and saved camera views required')
    def test_actual_city_pairs_and_cache_restoration(self):
        self.fixture('stage_lod_trials', ['stage6.jgs', os.environ['JGR_TEST_CITY_VIEWS']], defines=FLAGS)

    @unittest.skipUnless(os.environ.get('JGR_TEST_ASSETS') and os.environ.get('JGR_TEST_CITY_VIEWS') and
                         os.environ.get('JGR_TEST_GRIND_GSP'), 'bank-matched sign cache and saved camera views required')
    def test_actual_sign_pairs_clocks_and_cache_restoration(self):
        # GSP2/3 files are an archived rendering path. Select the cache built
        # for the same 36- or 39-model sign bank as JGR_TEST_ASSETS.
        self.fixture('grind_sign_lod_trials', ['grind_signs.jgc', 'grind_signs.bin', 'grind_lifts.jgc',
                     os.environ['JGR_TEST_GRIND_GSP'], 'source_data_player_fsca.jsd', 'zones6.bin',
                     os.environ['JGR_TEST_CITY_VIEWS']], sources=['psp/src/charpose.c', 'psp/src/ped_render_job.c',
                     'psp/src/zones.c'], defines=FLAGS)


if __name__ == '__main__':
    unittest.main()
