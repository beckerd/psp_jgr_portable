"""Exact body/effects/audio results across bounded pose reuse and cache eviction.

The host-only wrapper can suppress scopes to exercise the previous cache path.
Counters and switches are injected into a temporary translation unit, never
compiled into the game. All hierarchy, overlay, effect and anchor math is real.
"""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/portable'))
import test_native_pose


class PlayerBodyScopeTests(unittest.TestCase):
    def test_effects_audio_mutation_eviction_and_nested_lifetimes(self):
        self.run_fixture(False)

    def test_effects_state_with_player_detail_timing_enabled(self):
        self.run_fixture(True)

    def run_fixture(self, timing):
        with tempfile.TemporaryDirectory(prefix='jgr-player-body-') as tmp:
            temp = Path(tmp)
            source = (ROOT/'psp/src/player.c').read_text()
            source = source.replace('void player_root_matrix(const Player *p,float *m)\n{',
                                    'void player_root_matrix(const Player *p,float *m)\n{root_calls++;')
            cache = (ROOT/'psp/src/player_body_cache.inc').read_text().replace(
                'int player_body_snapshot_capture(const Player *p,PlayerBodySnapshot *snapshot)\n{',
                'int player_body_snapshot_capture(const Player *p,PlayerBodySnapshot *snapshot)\n{snapshot_calls++;')
            source = source.replace('#include "player_body_cache.inc"', cache)
            source = source.replace('#include "skatefx.inc"', '''
static void test_scope_begin(PlayerBodyScope *s,const Player *p)
{if(scopes_enabled)player_body_scope_begin(s,p);}
static void test_scope_end(PlayerBodyScope *s)
{if(scopes_enabled)player_body_scope_end(s);}
#define player_body_scope_begin test_scope_begin
#define player_body_scope_end test_scope_end
#include "skatefx.inc"
#undef player_body_scope_begin
#undef player_body_scope_end
''')
            helper = test_native_pose.PROBE
            helper = helper[helper.index('static void bind('):helper.index('static void all_synthetic(')]
            fixture = (ROOT/'psp/tests/player_body_scope.c').read_text()
            clocks = ''
            if timing:
                clocks = 'static unsigned profile_time; static unsigned sceKernelGetSystemTimeLow(void){return ++profile_time;}\n'
                fixture = fixture.replace('fixture_tables();effects(&bank);lifetimes(&bank);', '''
    fps_profile_frame_begin(0);fps_profile_phase(LOGIC_PLAYER,0);
    fixture_tables();effects(&bank);
    fps_profile_stop(profile_time);fps_profile_gameplay(1,1);fps_profile_submit();
    FpsProfileTotal measured;assert(fps_profile_pending(&measured));
    assert(measured.player_detail_calls[FPS_DETAIL_EFFECTS]==3072);
    assert(measured.player_detail_us[FPS_DETAIL_EFFECTS]>0);
    assert(measured.player_detail_us[FPS_DETAIL_EFFECTS]<=measured.player_us[FPS_PLAYER_REMAINDER]);
    fps_profile_frame_begin(profile_time);fps_profile_phase(LOGIC_RIVALS,profile_time);
    unsigned before=profile_time;effects(&bank);assert(profile_time==before);
    lifetimes(&bank);
''')
            probe = temp/'probe.c'
            probe.write_text(clocks + 'static unsigned root_calls,snapshot_calls;static int scopes_enabled=1;\n' +
                             source + '\n' + helper + '\n' +
                             fixture)
            executable = temp/'probe'
            command = ['cc', '-O1', '-g', '-std=gnu99', '-ffp-contract=off', '-Wall',
                       '-Werror', '-Wno-unused-function', '-Wno-unused-local-typedefs',
                       '-Wno-misleading-indentation', '-ffunction-sections', '-fdata-sections',
                       '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                       '-DJGR_DIAGNOSTICS=0', '-DJGR_PORTABLE_ASSETS=1',
                       '-DJGR_FPS_LOGGING='+str(int(timing)),
                       '-include', str(ROOT/'psp/tests/host_hud_tables.h'), '-include', 'assert.h',
                       '-I'+str(ROOT/'psp/src'), '-I'+str(ROOT/'psp/tests/render_stubs'),
                       '-I'+str(ROOT/'psp/tests/stubs'), str(probe), str(ROOT/'psp/src/charpose.c'),
                       str(ROOT/'psp/src/fps_profile.c'),
                       '-Wl,-dead_strip' if sys.platform=='darwin' else '-Wl,--gc-sections',
                       '-lm', '-o', str(executable)]
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
            result = subprocess.run([str(executable)], capture_output=True, text=True, timeout=60)
            self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
            print(result.stdout, end='')
            self.assertIn('body scope checks passed', result.stdout)


if __name__ == '__main__':
    unittest.main()
