"""Run production player contacts with the prepared city and mission geometry."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
TABLES = (
    'ptr_player_motion', 'ptr_player_tuning', 'ptr_player_body', 'motmap',
    'player_fsca', 'player_effects', 'player_sound_tables', 'kogane_water_data',
    'shibuya_portals', 'benten_portals', 'kogane_portals',
    'mixed_player_c__ground_types_0', 'mixed_player_c__grind_motions_0',
    'mixed_player_c__shallow_0', 'mixed_collision_source_h__table_0',
)


class RailWallTests(unittest.TestCase):
    def test_noise_cancellation_grind_into_solid_wall(self):
        self.run_city_fixture('rail_wall')

    def test_benten_actor_boxes_at_parked_truck(self):
        self.run_city_fixture('benten_actor_boxes')

    def test_fully_tagged_rival_finishes_grind(self):
        self.run_city_fixture('tagged_grind')

    def test_gameplay_idle_dances(self):
        self.run_city_fixture('player_idle')

    def run_city_fixture(self, name):
        assets = os.environ.get('JGR_TEST_ASSETS')
        if not assets:
            self.skipTest('Set JGR_TEST_ASSETS to the prepared game banks')
        with tempfile.TemporaryDirectory(prefix='jgr-city-collision-') as temp:
            temp = Path(temp)
            loader = temp / 'tables.c'
            loaders = ['source_data_' + table + '_load' for table in TABLES]
            loader.write_text('#include <assert.h>\n' +
                              ''.join(f'int {name}(void);\n' for name in loaders) +
                              'void load_player_tables(void) {\n' +
                              ''.join(f'    assert(!{name}());\n' for name in loaders) + '}\n')
            units = ['player', 'charpose', 'collide', 'zones', 'source_data_sections',
                     'source_data_pointers', 'source_data_io']
            if name == 'tagged_grind':
                units.extend(['ctrl', 'title_route'])
            units.extend('source_data_' + table for table in TABLES)
            executable = temp / name
            build = ['cc', '-std=gnu99', '-O1', '-g', '-ffp-contract=off',
                     '-ffunction-sections', '-fdata-sections', '-fsanitize=address,undefined',
                     '-fno-sanitize-recover=all', '-DJGR_DIAGNOSTICS=0', '-DJGR_PORTABLE_ASSETS=1',
                     '-DSOURCE_DATA_POINTER_ADDRESS(p)=((uintptr_t)(p)&0x3fffffffu)',
                     '-include', 'psp/tests/host_hud_tables.h', '-Ipsp/src',
                     '-Ipsp/tests/stubs', '-Ipsp/tests/render_stubs', str(loader),
                     f'psp/tests/{name}.c', *(f'psp/src/{unit}.c' for unit in units),
                     '-Wl,-dead_strip' if sys.platform == 'darwin' else '-Wl,--gc-sections',
                     '-lm', '-o', str(executable)]
            subprocess.run(build, check=True, cwd=ROOT)
            subprocess.run([str(executable)], check=True, cwd=Path(assets).resolve(), timeout=60)


if __name__ == '__main__':
    unittest.main()
