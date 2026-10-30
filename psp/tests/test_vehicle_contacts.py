"""Early traffic rejection with real player hierarchy, history and exact collisions."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[2]
class VehicleContactTests(unittest.TestCase):
    def test_far_near_history_portals_overlay_and_mode_transitions(self):
        with tempfile.TemporaryDirectory(prefix='jgr-vehicle-near-') as directory:
            temp=Path(directory)
            probe=temp/'probe.c'
            probe.write_text('#include <assert.h>\n'+(ROOT/'psp/src/player.c').read_text()+'\n'+(ROOT/'psp/tests/vehicle_contacts.c').read_text())
            exe=temp/'probe'
            command=['cc','-O1','-g','-std=gnu99','-ffp-contract=off','-ffunction-sections','-fdata-sections',
                     '-fsanitize=address,undefined','-fno-sanitize-recover=all','-DJGR_DIAGNOSTICS=0','-DJGR_PORTABLE_ASSETS=1',
                     '-Ipsp/src','-Ipsp/tests','-Ipsp/tests/render_stubs','-Ipsp/tests/stubs','-include','psp/tests/host_hud_tables.h',
                     str(probe),'psp/src/charpose.c','psp/src/pathworld.c','psp/src/pathcoll.c','psp/src/scene.c',
                     '-Wl,-dead_strip' if sys.platform=='darwin' else '-Wl,--gc-sections','-lm','-o',str(exe)]
            built=subprocess.run(command,cwd=ROOT,capture_output=True,text=True)
            self.assertEqual(built.returncode,0,built.stdout+built.stderr)
            ran=subprocess.run([str(exe)],cwd=ROOT,capture_output=True,text=True,timeout=120)
            self.assertEqual(ran.returncode,0,ran.stdout+ran.stderr)
            print(ran.stdout,end='')
            self.assertIn('checks passed',ran.stdout)
