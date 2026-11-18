"""Effects and future trail samples remain exact when idle history is omitted."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT/'tools/portable'))
import test_native_pose


class EffectDashHistoryTests(unittest.TestCase):
    def test_trail_sampler_clamps_to_each_character(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'sampler'
            subprocess.run(['cc', '-std=c11', '-fsanitize=address,undefined',
                            '-Ipsp/tests/render_stubs', '-Ipsp/tests/stubs', '-Ipsp/src',
                            'psp/tests/skate_trail_sampler.c', '-o', str(exe)], cwd=ROOT, check=True)
            subprocess.run([str(exe)], check=True)

    def test_all_characters_stops_restarts_recorded_inputs_and_audio(self):
        source = (ROOT/'psp/src/player.c').read_text()
        effects = (ROOT/'psp/src/skatefx.inc').read_text()
        # Force preparation on every tick, including hidden histories, as
        # the previous renderer did. Preserve every original math function.
        needle = 'int dash_history=recorded || ((p->motion_flags&64) && p->dash_held) || fx->dash_age>1;'
        self.assertEqual(effects.count(needle), 1)
        reference = effects.replace(needle, 'int dash_history=1;')
        names = set(re.findall(r'\b(?:void|float|int)\s+((?:effect_|effects_|player_effects_)\w*)\s*\(', reference))
        reference = re.sub(r'\b('+'|'.join(sorted(names, key=len, reverse=True))+r')\b',
                           lambda m: 'reference_'+m[0], reference)
        source = source.replace('#include "skatefx.inc"', effects+'\n'+reference)
        cache = (ROOT/'psp/src/player_body_cache.inc').read_text()
        # Independent cache storage prevents the oracle's matrices from
        # warming the candidate and hiding work or missing preparation.
        cache = cache.replace('static BodyCache entries[PLAYER_BODY_CACHE_SLOTS];',
                              'static BodyCache banks[2][PLAYER_BODY_CACHE_SLOTS];\n'
                              'BodyCache *entries=banks[test_variant];')
        source = source.replace('#include "player_body_cache.inc"', cache)
        helpers = test_native_pose.PROBE
        helpers = helpers[helpers.index('static void bind('):helpers.index('static void all_synthetic(')]
        fixture = (ROOT/'psp/tests/player_body_scope.c').read_text()
        fixture = fixture[:fixture.index('static void exact_geometry(')]
        with tempfile.TemporaryDirectory(prefix='jgr-effect-history-') as tmp:
            tmp = Path(tmp)
            (tmp/'test.c').write_text('static unsigned test_variant;\n'+source+'\n'+helpers+'\n'+fixture+'\n'+
                                     (ROOT/'psp/tests/effect_dash_history.c').read_text())
            command = ['cc', '-O1', '-g', '-std=gnu99', '-ffp-contract=off', '-Wall', '-Werror',
                       '-Wno-unused-function', '-Wno-unused-local-typedefs', '-Wno-misleading-indentation',
                       '-ffunction-sections', '-fdata-sections', '-fsanitize=address,undefined',
                       '-fno-sanitize-recover=all', '-DJGR_DIAGNOSTICS=0', '-DJGR_FPS_LOGGING=0',
                       '-DJGR_PORTABLE_ASSETS=1', '-include', str(ROOT/'psp/tests/host_hud_tables.h'),
                       '-include', 'assert.h', '-I'+str(ROOT/'psp/src'),
                       '-I'+str(ROOT/'psp/tests/render_stubs'), '-I'+str(ROOT/'psp/tests/stubs'),
                       str(tmp/'test.c'), str(ROOT/'psp/src/charpose.c'),
                       '-Wl,-dead_strip' if sys.platform=='darwin' else '-Wl,--gc-sections',
                       '-lm', '-o', str(tmp/'test')]
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
            result = subprocess.run([str(tmp/'test')], capture_output=True, text=True, timeout=60)
            self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
            print(result.stdout, end='')


if __name__ == '__main__':
    unittest.main()
