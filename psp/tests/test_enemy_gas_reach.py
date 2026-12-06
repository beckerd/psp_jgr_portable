"""Tear gas: the contact test's early answers never turn a sphere away that
the test itself would take up, on made-up clouds, turns and bodies; and the
contact test asks them only where it has the spheres of that frame."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / 'psp' / 'src'


class EnemyGasReach(unittest.TestCase):
    def test_answers_are_never_wrong(self):
        with tempfile.TemporaryDirectory(prefix='jgr-gas-reach-') as directory:
            exe = Path(directory) / 'gas-reach'
            subprocess.run([
                'cc', '-std=c11', '-O1', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                '-ffp-contract=off', '-Ipsp/tests/stubs', '-Ipsp/src', 'psp/tests/enemy_gas_reach.c',
                '-lm', '-o', str(exe)], cwd=ROOT, check=True)
            out = subprocess.run([str(exe)], cwd=directory, check=True, capture_output=True, text=True).stdout
        self.assertIn('enemy gas reach: ok', out)

    def test_the_contact_test_keeps_its_exact_path(self):
        text = (SRC / 'enemycombat.c').read_text()
        body = text[text.index('static void gas_contacts('):text.index('static unsigned shot_create(')]
        # A cloud is left out only where its spheres were kept from a cloud tested whole at that frame, and the
        # exact nodes, the exact sphere and body_contact follow for every other cloud, in the order they had.
        early = body.index('if(known && *known) {')
        self.assertLess(body.index('if(!s->active || s->state!=3 || s->alpha<=.4f)continue;'), early)
        self.assertLess(early, body.index('if(!near)continue;'))
        self.assertLess(body.index('if(!near)continue;'), body.index('source_trs_apply(pose.pos,angles,pose.scl,matrices[j],player_fsca_sin);'))
        self.assertLess(body.index('if(body_contact(w,center,local[3])>=0){if(!w->pending_attribute)w->pending_attribute=26;return;}'),
                        body.index('if(kept)enemy_gas_sphere_keep(kept[j],center,s->pos,sn,co);'))
        self.assertLess(body.index('if(kept)enemy_gas_sphere_keep(kept[j],center,s->pos,sn,co);'), body.index('if(kept)*known=1;'))
        self.assertEqual(body.count('continue;'), 5)
        # The kept places are dropped with the models they were found with.
        loader = text[text.index('static int ensure_gas_models('):text.index('static void gas_create(')]
        self.assertIn('memset(w->gas_offsets_known,0,sizeof w->gas_offsets_known);', loader)


if __name__ == '__main__':
    unittest.main()
