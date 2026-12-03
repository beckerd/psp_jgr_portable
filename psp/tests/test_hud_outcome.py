"""The play HUD when a mission is cleared or failed: the trick labels leave
the screen at once and pay their pending numbers exactly once, the play
displays go with them, and the result brings back only the displays its
class tallies. Nothing of it reaches the next attempt or mission."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class HudOutcome(unittest.TestCase):
    def test_labels_and_displays_leave_and_the_result_makes_its_own(self):
        with tempfile.TemporaryDirectory(prefix='jgr-hud-outcome-') as tmp:
            tmp = Path(tmp)
            # Compile the actual restart function against the fields it uses.
            player = (ROOT / 'psp/src/player.c').read_text()
            (tmp / 'restart.inc').write_text(
                player[player.index('void player_restart_score(Player *p)'):
                       player.index('void player_reset_controls(Player *p)')])
            exe = tmp / 'hud_outcome'
            subprocess.run([
                'cc', '-std=gnu11', '-O1', '-g', '-ffp-contract=off',
                '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
                '-DJGR_PORTABLE_ASSETS=1', '-Ipsp/src', '-Ipsp/tests', '-I' + str(tmp),
                'psp/tests/hud_outcome.c', '-lm', '-o', str(exe),
            ], cwd=ROOT, check=True)
            ran = subprocess.run([str(exe)], cwd=ROOT, capture_output=True, text=True, timeout=60)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
            self.assertIn("result's own made by class", ran.stdout)

    def test_clear_and_failure_close_the_labels_before_the_result(self):
        # The mission loop must close the labels in the tick the phase turns,
        # ahead of the result start that snapshots the score, and a mission
        # start must open them again.
        main = (ROOT / 'psp/src/main.c').read_text()
        close = 'if(L.ms.phase==1 || L.ms.phase==2)pl->score_add+=trick_hud_close(&pl->trick_hud);'
        self.assertEqual(main.count(close), 1)
        self.assertLess(main.index('mission_tick(&L.ms,&L.gf,pl->health<=0);'), main.index(close))
        self.assertLess(main.index(close), main.index('player_result_begin(pl,result_pos,result_angles);'))
        self.assertLess(main.index(close), main.index('result_hud_start(&L.result,'))
        begin = main[main.index('static void mission_begin(Level *L, const Mission *m, int set_idx)'):
                     main.index('static void mission_advance(Level *L)')]
        self.assertEqual(begin.count('player_restart_score(&L->pl);'), 1)
        # The same start makes a new health display in the play mode.
        self.assertEqual(begin.count('health_hud_init(&L->health_hud,L->pl.health_max);'), 1)

    def test_play_displays_are_taken_out_before_anything_is_drawn(self):
        main = (ROOT / 'psp/src/main.c').read_text()
        hide = 'hud_flags=hud_outcome_flags(hud_flags,L.ms.phase,L.result.active ? (unsigned)L.result.displays:0);'
        self.assertEqual(main.count(hide), 1)
        self.assertLess(main.index('unsigned hud_flags=L.mrec ? L.mrec->flags:0;'), main.index(hide))
        for draw in ('countdown_hud_draw(&countdown_models,',
                     'for(CanFlightTask *t=L.can_hud.children;t;t=t->next) {',
                     'hud_draw_game(&L.health_hud,&L.can_hud.counter,hud_flags|HUD_HIDE_TIME,L.score,0,player_fsca_sin);',
                     'hud_draw_timer(&L.timer_hud,hud_flags);'):
            self.assertEqual(main.count(draw), 1, draw)
            self.assertLess(main.index(hide), main.index(draw), draw)
        # The result's health display is the two bars without the frame.
        hud = (ROOT / 'psp/src/hud.c').read_text()
        self.assertEqual(hud.count('if(health->mode!=1)for(int i=0;i<4;i++)entry(i,0,0,1,0xffffffff,HUD_LEFT);'), 1)
        self.assertEqual(hud.count('entry(i,0,0,1,0xffffffff,HUD_LEFT);'), 1)


if __name__ == '__main__':
    unittest.main()
