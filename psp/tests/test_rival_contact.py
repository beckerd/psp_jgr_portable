"""Exercise both recipients of the same collision, including original immunity clocks."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]


class RivalContactTests(unittest.TestCase):
    def test_body_pairs_and_responses(self):
        sources = [
            'charpose.c', 'title_route.c', 'rival_body.c', 'graffiti_game.c', 'spray.c',
            'source_data_mixed_graffiti_game_c__tone_0.c', 'source_data_spraytab.c', 'source_data_mixed_spray_c__skills_0.c',
            'source_data_mixed_spray_score_h__cue_x_0.c', 'source_data_player_sound_tables.c', 'source_data_motmap.c', 'source_data_player_effects.c',
            'source_data_player_fsca.c', 'source_data_ptr_player_body.c', 'source_data_ptr_player_motion.c',
            'source_data_ptr_player_tuning.c',
        ]
        with tempfile.TemporaryDirectory(prefix='jgr-rival-contact-') as directory:
            exe = Path(directory) / 'rival-contact'
            command = [
                'cc', '-std=gnu99', '-O1', '-g', '-ffp-contract=off', '-ffunction-sections',
                '-fdata-sections', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                '-DJGR_DIAGNOSTICS=0', '-DJGR_PORTABLE_ASSETS=1',
                '-Ipsp/src', '-Ipsp/tests/render_stubs', '-Ipsp/tests/stubs',
                '-include', 'psp/tests/host_hud_tables.h', 'psp/tests/rival_contact.c',
                *('psp/src/' + source for source in sources),
                '-Wl,-dead_strip' if sys.platform == 'darwin' else '-Wl,--gc-sections',
                '-lm', '-o', str(exe),
            ]
            subprocess.run(command, cwd=ROOT, check=True)
            subprocess.run([str(exe)], cwd=directory, check=True)


if __name__ == '__main__':
    unittest.main()
