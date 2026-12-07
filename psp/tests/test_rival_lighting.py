"""Rival gang model lighting in waiting and chase encounters."""
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / 'psp' / 'src'


class RivalLighting(unittest.TestCase):
    def test_model_lighting_defaults_on_and_can_be_disabled_independently(self):
        for flags, expected in (([], 1), (['-DJGR_RIVAL_LIGHTING=0'], 0)):
            with self.subTest(flags=flags):
                source = f'''#include "charanim_scope.h"
#include "level_shadow_draw.h"
#if JGR_RIVAL_LIGHTING != {expected} || JGR_RIVAL_SHADOWS != 0
#error Unexpected rival model lighting or ground shadow setting
#endif
'''
                subprocess.run(['cc', '-E', '-I', str(SRC), *flags, '-x', 'c', '-'],
                               input=source, text=True, stdout=subprocess.DEVNULL, check=True)

    def test_encounter_lighting_covers_both_roster_models_before_the_fade(self):
        main = (SRC / 'main.c').read_text()
        self.assertEqual(main.count('int rival=g->mode==1 && g->kind>=18 && g->kind<=20;'), 1)
        loop = main[main.index('int rival=g->mode==1 && g->kind>=18 && g->kind<=20;'):]
        loop = loop[:loop.index('if(lit)chars_skater_end(shading);') + 40]
        self.assertEqual(loop.count('int lit=rival && JGR_RIVAL_LIGHTING && (bank!=&chars || item->mode!=3);'), 1)
        self.assertEqual(loop.count('if(lit)shading=chars_skater_begin(m);'), 1)
        self.assertEqual(loop.count('chars_skater_begin('), 1)
        self.assertLess(loop.index('if(lit)shading=chars_skater_begin(m);'), loop.index('chars_draw_one_xf(bank,ch,root,motion,frame);'))
        self.assertLess(loop.index('chars_draw_one_xf(bank,ch,root,motion,frame);'), loop.index('if(lit)chars_skater_end(shading);'))

    def test_the_three_of_a_chase_follow_the_switch_and_the_others_keep_the_light(self):
        main = (SRC / 'main.c').read_text()
        self.assertEqual(main.count('static void draw_player(Chars *chars,int model,const Player *p,int human,int lit)'), 1)
        body = main[main.index('static void draw_player(Chars *chars,int model,const Player *p,int human,int lit)'):]
        body = body[:body.index('\n}\n')]
        self.assertEqual(body.count('if(lit)shading=chars_skater_begin(p);'), 1)
        self.assertEqual(body.count('if(lit)chars_skater_end(shading);'), 1)
        self.assertEqual(body.count('chars_skater_begin('), 1)
        # Every caller says which it is: the player, a challenger from the roster, a rival body.
        calls = [line.strip() for line in main.split('\n') if 'draw_player(' in line and 'static void' not in line and 'endingplay_draw_player' not in line]
        self.assertEqual(len(calls), 4, calls)
        self.assertEqual(main.count('draw_player(&chars,pchar,pl,1,1);'), 1)
        self.assertEqual(main.count('draw_player(&chars,model,p,0,1);'), 2)
        self.assertEqual(main.count('else draw_player(&L.rival_body,row,p,0,!chase || JGR_RIVAL_LIGHTING);'), 1)
        self.assertEqual(main.count('JGR_RIVAL_LIGHTING'), 3)


if __name__ == '__main__':
    unittest.main()
