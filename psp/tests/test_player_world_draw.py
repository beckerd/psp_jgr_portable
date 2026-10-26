"""Exact pre-audit gameplay oracles and host-only operation counts."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT/'tools/portable'))
import test_native_pose


class PlayerWorldTests(unittest.TestCase):
    def run_fixture(self, name):
        with tempfile.TemporaryDirectory(prefix='jgr-world-audit-') as tmp:
            tmp = Path(tmp)
            sources = []
            if name in ('world_pose', 'world_pose_native'):
                helper = test_native_pose.PROBE
                helper = helper[helper.index('static void bind('):helper.index('static void all_synthetic(')]
                source = (ROOT/'psp/src/player.c').read_text()
                fixture = (ROOT/'psp/tests/world_pose.c').read_text()
                if name == 'world_pose_native':
                    # Compile the actual setup TU, including its arithmetic
                    # substitutions and span adapters, against the old player.
                    source = (ROOT/'psp/src/portable_native_player.c').read_text()
                    fixture = fixture.replace('chars_pose_forget();', 'chars_pose_forget();jgr_native_chars_pose_forget();')
                    fixture = fixture.replace('assert(new_lookups<old_lookups/10 && new_prepares<=old_prepares);',
                                              'assert(new_prepares<=old_prepares);')
                    # The direct span API check below is gameplay-only; native
                    # adapters deliberately expose no worker/cache fields.
                    fixture = fixture.replace('spans(&bank);', '').replace('spans(&other);', '')
                    begin = fixture.index('static void spans(')
                    end = fixture.index('int main(void)', begin)
                    fixture = fixture[:begin]+fixture[end:]
                    sources.append('psp/src/portable_native_pose.c')
                source += '\n'+helper+'\n'+fixture
                (tmp/'probe.c').write_text(source)
                pose = (ROOT/'psp/src/charpose.c').read_text().replace(
                    'CharSampleCursor *cursor)\n{', 'CharSampleCursor *cursor)\n{test_pose_prepares++;')
                cache = (ROOT/'psp/src/pose_cache.inc').read_text().replace(
                    'static int pose_cache_find(const PoseKey *key)\n{', 'static int pose_cache_find(const PoseKey *key)\n{test_pose_lookups++;')
                pose = pose.replace('#include "pose_cache.inc"', cache)
                (tmp/'charpose.c').write_text('unsigned test_pose_lookups,test_pose_prepares;\n'+pose)
                sources += [str(tmp/'probe.c'), str(tmp/'charpose.c')]
            else:
                sources = ['psp/tests/world_contacts.c', 'psp/src/pathcoll.c', 'psp/src/scene.c']
            exe = tmp/'probe'
            command = ['cc', '-O1', '-g', '-std=gnu99', '-ffp-contract=off',
                       '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                       '-ffunction-sections', '-fdata-sections', '-DJGR_DIAGNOSTICS=0', '-DJGR_PORTABLE_ASSETS=1',
                       '-Ipsp/src', '-Ipsp/tests', '-Ipsp/tests/render_stubs', '-Ipsp/tests/stubs',
                       '-include', 'psp/tests/host_hud_tables.h', '-include', 'assert.h', *sources,
                       '-Wl,-dead_strip' if sys.platform=='darwin' else '-Wl,--gc-sections', '-lm', '-o', str(exe)]
            built = subprocess.run(command, cwd=ROOT, capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stdout+built.stderr)
            ran = subprocess.run([str(exe)], cwd=ROOT, capture_output=True, text=True, timeout=120)
            self.assertEqual(ran.returncode, 0, ran.stdout+ran.stderr)
            self.assertIn('checks passed', ran.stdout)
            print(ran.stdout, end='')

    def test_animation_and_shared_pose_spans(self):
        self.run_fixture('world_pose')

    def test_installer_player_preserves_source_rounded_sampling(self):
        self.run_fixture('world_pose_native')

    def test_vehicle_contacts_movement_eviction_and_history(self):
        self.run_fixture('world_contacts')
