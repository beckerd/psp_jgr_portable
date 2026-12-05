"""Tanks' solids: the reader of the prepared shape, the pose against the node
matrices the models use and the solids a level keeps, all on a made-up shape;
with a prepared installation its tank_solid.bin is stood up as well. The aim
turns the turret in the three places that pose a tank."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / 'psp' / 'src'


class TankSolid(unittest.TestCase):
    def test_shape_pose_and_solids(self):
        prepared = []
        assets = os.environ.get('JGR_TEST_ASSETS')
        if assets:
            # A complete installation of this revision has the file.
            path = Path(assets).resolve() / 'tank_solid.bin'
            self.assertTrue(path.is_file(), path)
            prepared.append(str(path))
        with tempfile.TemporaryDirectory(prefix='jgr-tank-solid-') as directory:
            exe = Path(directory) / 'tank-solid'
            subprocess.run([
                'cc', '-std=c11', '-O1', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                '-ffp-contract=off', '-Ipsp/tests/stubs', '-Ipsp/src', 'psp/tests/tank_solid.c',
                '-lm', '-o', str(exe)], cwd=ROOT, check=True)
            out = subprocess.run([str(exe), *prepared], cwd=directory, check=True, capture_output=True, text=True).stdout
        self.assertIn('tank solid: ok', out)
        if prepared:
            self.assertIn('prepared tank solid:', out)

    def test_the_aim_turns_the_turret(self):
        # 0a0bfc: the drawn tank (moving and parked) and the shell's barrel
        # take the aim on the turret's node, as the solid does.
        places = (('main.c', 'enemy_tank_turret(pose[ENEMY_TANK_TURRET].ang,&pose[ENEMY_TANK_TURRET].ev,m->aim);'),
                  ('npc.c', 'enemy_tank_turret(pose[ENEMY_TANK_TURRET].ang,&pose[ENEMY_TANK_TURRET].ev,p->tank.aim);'),
                  ('enemycombat.c', 'enemy_tank_turret(poses[ENEMY_TANK_TURRET].ang,&poses[ENEMY_TANK_TURRET].ev,aim);'))
        for name, call in places:
            text = (SRC / name).read_text()
            self.assertEqual(text.count(call), 1, name)
            self.assertEqual(text.count('enemy_tank_turret('), 1, name)
            self.assertNotIn('ang[1]+=m->aim', text)
            self.assertNotIn('ang[1]+=p->tank.aim', text)
            self.assertNotIn('ang[1]+=aim', text)

    def test_solids_change_where_nothing_reads_the_level(self):
        # The level's surfaces are borrowed by the street pedestrians' reader
        # from pedestrian_start to npcs_update_finish: the tanks' requests are
        # carried out before it starts, and nowhere else.
        npc = (SRC / 'npc.c').read_text()
        begin = npc[npc.index('void npcs_update_begin('):npc.index('void npcs_update_finish(')]
        self.assertLess(begin.index('pedestrian_finish();'), begin.index('npcs_tank_solids_sync(s,px,py,pz);'))
        self.assertLess(begin.index('npcs_tank_solids_sync(s,px,py,pz);'), begin.index('pedestrian_start(s);'))
        for name in ('npc.c', 'main.c', 'gang.c', 'enemycombat.c'):
            text = (SRC / name).read_text()
            self.assertEqual(text.count('tank_solids_apply('), 1 if name == 'npc.c' else 0, name)
            self.assertNotIn('tank_solids_stand(', text)


if __name__ == '__main__':
    unittest.main()
