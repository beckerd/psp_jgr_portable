"""PatCar production controller and pose sampler, including optional real clips."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class PatcarAnimation(unittest.TestCase):
    def test_turns_hold_without_render_clock_resets(self):
        with tempfile.TemporaryDirectory(prefix='jgr-patcar-') as tmp:
            tmp = Path(tmp)
            # Compile the actual isolated controller / render selector. Only
            # trigger input and unrelated actor APIs are host adapters.
            source = (ROOT / 'psp/src/gang.c').read_text()
            mover = source[source.index('static void mover_set_unit_state'):source.index('/* Types 13/15/32')]
            nav = (ROOT / 'psp/src/gang_navigation.inc').read_text()
            steer = nav[nav.index('static void steer('):nav.index('/* FUN_8c071f40')]
            main = (ROOT / 'psp/src/main.c').read_text()
            selector = main[main.index('static float gang_render_frame('):main.index('static int gang_model(int kind);')]
            (tmp / 'production.inc').write_text(steer + mover + selector)
            exe = tmp / 'patcar'
            dead = '-Wl,-dead_strip' if sys.platform == 'darwin' else '-Wl,--gc-sections'
            subprocess.run([
                'cc', '-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                '-Wno-unused-parameter', '-Wno-unused-local-typedef', '-ffp-contract=off', '-ffunction-sections', '-fdata-sections',
                '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                '-DJGR_PORTABLE_ASSETS=1', '-DJGR_DIAGNOSTICS=0',
                '-Ipsp/src', '-Ipsp/tests/render_stubs', '-Ipsp/tests/stubs', '-I'+str(tmp),
                'psp/tests/patcar_animation.c', 'psp/src/charpose.c', dead, '-lm', '-o', str(exe),
            ], cwd=ROOT, check=True)
            assets = os.environ.get('JGR_TEST_ASSETS')
            args = [str(Path(assets) / name) for name in
                    ('chars_compact.jgc', 'source_data_main_remaining_enemy_maps.jsd')] if assets else []
            ran = subprocess.run([str(exe), *args], cwd=ROOT, capture_output=True, text=True, timeout=30)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
            print(ran.stdout.splitlines()[-1])


if __name__ == '__main__':
    unittest.main()
