"""The members of a rival gang are drawn without the skaters' light
(JGR_RIVAL_LIGHTING); the player and a lone challenger keep it."""
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / 'psp' / 'src'


class RivalLighting(unittest.TestCase):
    def test_the_switch_is_off_and_can_be_set_from_outside(self):
        scope = (SRC / 'charanim_scope.h').read_text()
        self.assertEqual(scope.count('#ifndef JGR_RIVAL_LIGHTING\n#define JGR_RIVAL_LIGHTING 0\n#endif\n'), 1)
        self.assertEqual(scope.count('JGR_RIVAL_LIGHTING'), 2)

    def test_waiting_members_take_the_light_by_the_switch_alone(self):
        main = (SRC / 'main.c').read_text()
        self.assertEqual(main.count('int rival=g->mode==1 && g->kind>=18 && g->kind<=20;'), 1)
        loop = main[main.index('int rival=g->mode==1 && g->kind>=18 && g->kind<=20;'):]
        loop = loop[:loop.index('if(lit)chars_skater_end(shading);') + 40]
        self.assertEqual(loop.count('int lit=rival && JGR_RIVAL_LIGHTING;'), 1)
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
