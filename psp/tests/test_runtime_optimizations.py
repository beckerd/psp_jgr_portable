"""Compile the game Makefile's effective configuration without a PSP SDK."""
from pathlib import Path
import shlex
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
PSP = ROOT / 'psp'
ENABLED = ('CITY_MESH_REDUCE', 'CITY_PLAN', 'CITY_PARTIAL',
           'CITY_MATERIAL_ORDER', 'CITY_PALETTE_TRIM', 'STATIC_PROPS',
           'PROP_BOUNDS', 'VEHICLE_NEAR', 'ARROW_EARLY', 'ARROW_CENTER',
           'CITY_PREP_REUSE', 'CITY_REPLAY')
DISABLED = ('DIAGNOSTICS', 'VIEW_CAPTURE', 'TEST_FIXTURES', 'CITY_CHAIN',
            'MATERIAL_CLASSIFY', 'CITY_PLAN_PROBE', 'CITY_PARTIAL_PROBE',
            'GE_SCHEDULE_PROBE', 'WORKLOAD_PROBE', 'CITY_TIMING', 'FPS_SUMMARY',
            'SAVINGS_PROBE', 'GRIND_PROBE', 'GRIND_FOCUS', 'GRIND_HOTSPOTS', 'GRIND_LOD_TRIALS', 'SHADOW_COST')


class RuntimeOptimizationTests(unittest.TestCase):
    def check_game(self, logging=0, overrides=()):
        with tempfile.TemporaryDirectory(prefix='jgr-runtime-config-') as name:
            tmp = Path(name)
            (tmp / 'lib').mkdir()
            (tmp / 'lib/build.mak').write_text('')
            query = tmp / 'query.mk'
            query.write_text("runtime_config_flags:\n\t@printf '%s\\n' '$(CFLAGS)'\n")
            make = shutil.which('gmake') or shutil.which('make')
            flags = subprocess.check_output([
                make, '-s', '--no-print-directory', '-f', 'Makefile', '-f', str(query),
                'runtime_config_flags', 'PSPSDK=' + str(tmp),
                'FPS_LOGGING=' + str(logging),
                'JGR_EXTRA_CFLAGS=' + ' '.join('-DJGR_' + key + '=0' for key in overrides),
            ], cwd=PSP, text=True)
            # Keep actual preprocessor inputs, removing PSP-only codegen flags.
            inputs = []
            args = iter(shlex.split(flags))
            for arg in args:
                if arg == '-include':
                    inputs.extend((arg, next(args)))
                elif arg.startswith(('-D', '-I')):
                    inputs.append(arg)
            expected = {key: int(key not in overrides) for key in ENABLED}
            expected.update({key: 0 for key in DISABLED})
            expected.update(FPS_LOGGING=logging, RUNTIME_REPORTS=logging, WORLD_RESOLUTION=4)
            source = tmp / 'config.c'
            source.write_text('#include "diagnostics.h"\n#include "savings_probe.h"\n#include "shadow_cost.h"\n' + ''.join(
                f'_Static_assert(JGR_{key} == {value}, "{key}");\n'
                for key, value in expected.items()) + 'int main(void){return 0;}\n')
            exe = tmp / 'config'
            subprocess.run(['cc', '-std=gnu99', '-Wall', '-Werror', '-Isrc',
                            *inputs, str(source), '-o', str(exe)],
                           cwd=PSP, check=True, capture_output=True, text=True)
            subprocess.run([str(exe)], check=True)

    def test_ordinary_game_build_enables_accepted_optimizations(self):
        self.check_game()

    def test_release_target_clears_inherited_capture_options(self):
        with tempfile.TemporaryDirectory(prefix='jgr-release-target-') as name:
            tmp=Path(name);(tmp/'lib').mkdir();(tmp/'lib/build.mak').write_text('')
            record=tmp/'record.py';record.write_text('import sys,json\nprint(json.dumps(sys.argv[1:]))\n')
            make=shutil.which('gmake') or shutil.which('make')
            result=subprocess.check_output([make,'-s','--no-print-directory','release','PSPSDK='+str(tmp),
                'MAKE=python3 '+str(record),'DIAGNOSTICS=1','FPS_LOGGING=1','VIEW_CAPTURE=1',
                'DEVICE_SETUP=0','INSTALLER_DEVELOPMENT=1','JGR_EXTRA_CFLAGS=-DJGR_GRIND_PROBE=1'],cwd=PSP,text=True)
            import json
            self.assertEqual(json.loads(result),['all','RUNTIME_REPORTS=0','DIAGNOSTICS=0','FPS_LOGGING=0','VIEW_CAPTURE=0','VIEW_DIAGNOSTIC=0',
                'DEVICE_SETUP=1','INSTALLER_DEVELOPMENT=0','JGR_EXTRA_CFLAGS='])

    def test_profiling_preserves_gameplay_configuration(self):
        self.check_game(logging=1)

    def test_explicit_reference_paths_override_defaults(self):
        self.check_game(overrides=ENABLED[:5])

    def test_converter_remains_independent(self):
        with tempfile.TemporaryDirectory(prefix='jgr-setup-config-') as name:
            source = Path(name) / 'setup.c'
            source.write_text('#include "runtime_optimizations.h"\n' + ''.join(
                f'#ifdef JGR_{key}\n#error Unexpected gameplay setting {key}\n#endif\n'
                for key in ENABLED) + 'int main(void){return 0;}\n')
            subprocess.run(['cc', '-std=gnu99', '-Wall', '-Werror', '-DJGR_DEVICE_SETUP=1',
                            '-Ipsp/src', str(source), '-o', str(Path(name) / 'setup')],
                           cwd=ROOT, check=True, capture_output=True, text=True)


if __name__ == '__main__':
    unittest.main()
