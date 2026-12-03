"""Route vehicles (PatCar, Bike, Benz): production route, action, unit and
body code, the production trigger predicates and pose selector; with prepared
assets also the real clips and every mission that starts such routes on its
real level: the six cars of the Kogane set, without and with the solid of the
set's parked patrol car, the nine Bikes and five Benz of two Shibuya sets and
the eight Benz of a Benten set, whose parked cars become solids."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class PatcarAnimation(unittest.TestCase):
    def test_route_actions_bodies_and_mission_sets(self):
        with tempfile.TemporaryDirectory(prefix='jgr-patcar-') as tmp:
            tmp = Path(tmp)
            # Compile the actual code: the angle helpers, the trigger
            # predicates with patcar_drive.inc, the route-follower section
            # and the render selector. Only the level and the player are
            # host adapters.
            gang = (ROOT / 'psp/src/gang.c').read_text()
            heli = (ROOT / 'psp/src/heli_flight.inc').read_text()
            main = (ROOT / 'psp/src/main.c').read_text()
            include = '#include "patcar_drive.inc"'
            (tmp / 'helpers.inc').write_text(heli[heli.index('static float heli_cos'):heli.index('static void heli_forward')])
            trigger = gang[gang.index('static int xz_cross'):gang.index(include)] + include + '\n'
            mover = gang[gang.index('void gang_spawn_mover'):gang.index('/* Types 13/15/32')]
            matrix = gang[gang.index('void gang_member_matrix'):gang.index('unsigned gang_graffiti_member_tick')]
            selector = main[main.index('static float gang_render_frame('):main.index('static int gang_model(int kind);')]
            (tmp / 'production.inc').write_text(trigger + mover + matrix + selector)
            common = ['-O1', '-g', '-ffp-contract=off', '-ffunction-sections', '-fdata-sections',
                      '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                      '-DJGR_PORTABLE_ASSETS=1', '-DJGR_DIAGNOSTICS=0',
                      '-Ipsp/src', '-Ipsp/tests/render_stubs', '-Ipsp/tests/stubs', '-I' + str(tmp)]
            collide = tmp / 'collide.o'
            subprocess.run(['cc', '-std=gnu99', *common, '-include', 'psp/tests/host_hud_tables.h',
                            '-DSOURCE_DATA_POINTER_ADDRESS(p)=((uintptr_t)(p)&0x3fffffffu)',
                            '-c', 'psp/src/collide.c', '-o', str(collide)], cwd=ROOT, check=True)
            exe = tmp / 'patcar'
            dead = '-Wl,-dead_strip' if sys.platform == 'darwin' else '-Wl,--gc-sections'
            subprocess.run([
                'cc', '-std=gnu11', *common, '-Wall', '-Wextra', '-Werror',
                '-Wno-unused-parameter', '-Wno-unused-function', '-Wno-unused-local-typedef',
                'psp/tests/patcar_animation.c', 'psp/src/charpose.c', str(collide), dead, '-lm', '-o', str(exe),
            ], cwd=ROOT, check=True)
            assets = os.environ.get('JGR_TEST_ASSETS')
            args = [str(Path(assets).resolve() / name) for name in
                    ('chars_compact.jgc', 'source_data_main_remaining_enemy_maps.jsd',
                     'stage2.col', 'set10_groups.bin', 'policecar.col',
                     'stage1.col', 'set2_groups.bin', 'set4_groups.bin',
                     'stage3.col', 'set23_groups.bin', 'policebenz.col', 'policevehicles.jgc')] if assets else []
            ran = subprocess.run([str(exe), *args], cwd=ROOT, capture_output=True, text=True, timeout=120)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
            if assets:
                self.assertIn('Kogane set: 6 cars', ran.stdout)
                self.assertIn('Kogane set with the parked car solid', ran.stdout)
                self.assertIn('Shibuya set 2: 9 Bikes in 3 groups', ran.stdout)
                self.assertIn('Shibuya set 4: 5 Benz parked as solids', ran.stdout)
                self.assertIn('Benten set 23: 8 Benz parked as solids', ran.stdout)
                self.assertIn("Benz: the roster's two models are the parked Benz's 7 nodes and 12 batches (911 vertices); "
                              'their picture keeps 7 lower levels', ran.stdout)
                self.assertIn("Vehicle pictures: 4 of the cast (patrol car 128, bike 256, Benz 128 wide) and the parked bank's 4 "
                              "keep their own levels; 3 parked pictures are the cast's bytes", ran.stdout)
            print(ran.stdout, end='')


if __name__ == '__main__':
    unittest.main()
