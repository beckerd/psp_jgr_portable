"""Formation navigation and, with prepared assets, city floor collisions."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class GangNavigation(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory(prefix='jgr-gang-navigation-')
        cls.addClassCleanup(cls.build.cleanup)
        cls.exe = Path(cls.build.name) / 'gang-navigation'
        subprocess.run([
            'cc', '-std=c99', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
            '-Wno-unused-local-typedef', '-Wno-unused-function', '-Wno-unused-parameter',
            '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
            '-DJGR_PORTABLE_ASSETS=1', '-DJGR_DIAGNOSTICS=0',
            '-Ipsp/tests/render_stubs', '-Ipsp/tests/stubs',
            'psp/tests/gang_navigation.c', '-lm', '-o', str(cls.exe),
        ], cwd=ROOT, check=True)

    def run_case(self, name):
        subprocess.run([str(self.exe), name], check=True, env={
            **os.environ, 'ASAN_OPTIONS': 'halt_on_error=1',
            'UBSAN_OPTIONS': 'halt_on_error=1',
        })

    def test_direct_pursuit_and_stopping(self):
        self.run_case('pursuit')

    def test_authored_portals_and_arrival(self):
        self.run_case('path')

    def test_player_leaves_and_reenters_navigation(self):
        self.run_case('graph')

    def test_leader_has_no_artificial_wall_turn(self):
        self.run_case('wall')

    def test_route_is_kept_while_target_stays_in_its_node(self):
        self.run_case('kept')

    def test_route_never_returns_through_its_start_node(self):
        self.run_case('start')

    def test_graph_lookup_turns_then_moves(self):
        self.run_case('offset')

    def test_floor_queries_match_full_probes(self):
        assets = os.environ.get('JGR_TEST_ASSETS')
        if not assets:
            self.skipTest('Set JGR_TEST_ASSETS to prepared city collision banks')
        exe = Path(self.build.name) / 'gang-floor'
        subprocess.run([
            'cc', '-std=gnu99', '-O1', '-g', '-ffp-contract=off',
            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
            '-ffunction-sections', '-fdata-sections', '-DJGR_PORTABLE_ASSETS=1',
            '-DJGR_DIAGNOSTICS=0', '-Ipsp/src', '-Ipsp/tests/render_stubs', '-Ipsp/tests/stubs',
            '-include', 'psp/tests/host_hud_tables.h',
            '-DSOURCE_DATA_POINTER_ADDRESS(p)=((uintptr_t)(p)&0x3fffffffu)',
            'psp/tests/gang_floor.c',
            '-Wl,-dead_strip' if sys.platform == 'darwin' else '-Wl,--gc-sections',
            '-lm', '-o', exe,
        ], cwd=ROOT, check=True)
        subprocess.run([exe, Path(assets).resolve()], check=True)

    def test_squads_read_the_last_graph_that_held_the_player(self):
        self.run_case('held')
        main = (ROOT / 'psp/src/main.c').read_text()
        query = main.index('const GGraph *player_graph;')
        loop = main[query:main.index('if (gang_reports_police(g))', query)]
        held = 'player_graph=gang_player_route(&L.combat.gang,L.graphs_ok?&L.graphs:NULL,area,player_graph,pp,&off);'
        self.assertEqual(main.count(held), 1)
        # Both the route bookkeeping and the off-graph flag come from that call.
        self.assertLess(loop.index(held), loop.index('gang_player_graph(g,player_graph)'))
        self.assertLess(loop.index(held), loop.index('gang_tick(g, &L.graphs, area, pp, pl->speed, off,'))
        # A mission's graphs replace the ones the held pointer came from.
        begin = main[main.index('static void mission_begin('):]
        self.assertLess(begin.index('L->combat.gang.route_begun = 0;'), begin.index('graphs_load(&L->graphs'))


if __name__ == '__main__':
    unittest.main()
