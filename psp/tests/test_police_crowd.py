"""Run crowd and pursuit scenarios through the production gang controller."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / 'psp' / 'src'


class PoliceCrowdTests(unittest.TestCase):
    def test_encounters(self):
        self.run_controller('police_crowd')

    def test_pursuit(self):
        self.run_controller('police_pursuit')

    def test_waiting_squad_faces_its_record(self):
        # 070bc4 copies the record's angle; the half-turn belongs to the
        # formation table (police_pursuit: formation_side), not to the squad.
        main = (SRC / 'main.c').read_text()
        self.assertEqual(main.count('typ, typ, pos, typ==1?yaw+3.14159265f:yaw, cnt, g, trig, quad);'), 1)

    def run_controller(self, fixture):
        # Link the portable table storage used by gang_tick's actor dispatch.
        # The fixture supplies its own movement parameters and needs no disc data.
        data = [*SRC.glob('source_data_mixed_gang_c__*.c'),
                *SRC.glob('source_data_mixed_police_member_inc__*.c'),
                *SRC.glob('source_data_onishima_*.c')]
        for family in ('bomb', 'burning', 'killer', 'para', 'riot', 'taban'):
            data.append(SRC / f'source_data_ptr_{family}_source.c')
        data.extend([SRC / 'source_data_police_clips.c', SRC / 'source_data_dog_source.c'])
        with tempfile.TemporaryDirectory(prefix='jgr-police-crowd-') as directory:
            exe = Path(directory) / 'police-crowd'
            subprocess.run([
                'cc', '-std=gnu99', '-O1', '-g', '-ffp-contract=off', '-ffunction-sections',
                '-fdata-sections', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                '-D__PSP__', '-DJGR_DIAGNOSTICS=0', '-DJGR_PORTABLE_ASSETS=1',
                '-Ipsp/src', '-Ipsp/tests/render_stubs', '-Ipsp/tests/stubs',
                ROOT / 'psp/tests' / (fixture + '.c'), SRC / 'gang.c', SRC / 'helidestruct.c', *data,
                '-Wl,-dead_strip' if sys.platform == 'darwin' else '-Wl,--gc-sections',
                '-lm', '-o', exe,
            ], cwd=ROOT, check=True)
            subprocess.run([exe], cwd=directory, check=True)


if __name__ == '__main__':
    unittest.main()
