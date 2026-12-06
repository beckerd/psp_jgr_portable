"""A point on one bone (a muzzle, a hand, a seat) needs that bone's matrix and
the matrices of the bones above it, not the whole skeleton's: the chain's
matrices are the whole skeleton's bit for bit, on made-up skeletons and, with
prepared assets, on every model of every bank."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / 'psp' / 'src'


class BoneChain(unittest.TestCase):
    def build(self, directory):
        exe = Path(directory) / 'bone-chain'
        dead = '-Wl,-dead_strip' if sys.platform == 'darwin' else '-Wl,--gc-sections'
        built = subprocess.run([
            'cc', '-std=gnu99', '-O1', '-g', '-ffp-contract=off', '-fsanitize=address,undefined',
            '-fno-sanitize-recover=all', '-ffunction-sections', '-fdata-sections', dead,
            '-DJGR_PORTABLE_ASSETS=1', '-DJGR_DIAGNOSTICS=0',
            '-Ipsp/src', '-Ipsp/tests/render_stubs', '-Ipsp/tests/stubs',
            '-include', 'psp/tests/host_hud_tables.h', 'psp/tests/bone_chain.c', 'psp/src/charpose.c',
            '-lm', '-o', str(exe)], cwd=ROOT, capture_output=True, text=True)
        self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
        return exe

    def test_made_up_skeletons(self):
        with tempfile.TemporaryDirectory(prefix='jgr-bone-chain-') as directory:
            ran = subprocess.run([str(self.build(directory))], cwd=directory, capture_output=True, text=True, timeout=600)
        self.assertEqual(ran.returncode, 0, ran.stderr[-2000:])
        self.assertIn('bone chains: ok', ran.stdout)

    def test_every_prepared_model(self):
        assets = os.environ.get('JGR_TEST_ASSETS')
        if not assets:
            self.skipTest('Set JGR_TEST_ASSETS for the prepared model banks')
        banks = sorted(str(path) for path in Path(assets).glob('*.jgc'))
        self.assertTrue(banks)
        with tempfile.TemporaryDirectory(prefix='jgr-bone-chain-') as directory:
            ran = subprocess.run([str(self.build(directory)), *banks], cwd=directory,
                                 capture_output=True, text=True, timeout=1200)
        self.assertEqual(ran.returncode, 0, ran.stderr[-2000:])
        self.assertIn('bone chains: ok', ran.stdout)
        words = ran.stdout.split()
        self.assertGreater(int(words[words.index('models') - 1]), 0, ran.stdout)
        print(ran.stdout.strip())

    def test_who_asks_for_a_chain(self):
        # The points the enemies' code asks for, each with the bones it names. The drawn
        # skeletons (enemycombat_draw.c) and the tanks' turret and shell keep the whole.
        combat = (SRC / 'enemycombat.c').read_text()
        burning = (SRC / 'burning_combat.inc').read_text()
        for text, call in ((combat, 'unsigned long long chain=chars_bone_chain(c,ch,0);'),
                           (combat, 'unsigned long long chain=chars_bone_chain(c,ch,9)|chars_bone_chain(c,ch,11);'),
                           (combat, 'unsigned long long chain=chars_bone_chain(c,ch,(unsigned)ENEMY_HARDPOINTS[index].bone);'),
                           (combat, 'unsigned long long chain=chars_bone_chain(c,ch,TABAN_ANCHOR_BONE);'),
                           (burning, 'unsigned long long chain=chars_bone_chain(c,ch,(unsigned)FIRE_ANCHORS[0].bone)|'
                                     'chars_bone_chain(c,ch,(unsigned)FIRE_ANCHORS[1].bone);'),
                           (burning, 'unsigned long long chain=chars_bone_chain(c,ch,(unsigned)KAIRIKI_ANCHORS[anchor].bone);')):
            self.assertEqual(text.count(call), 1, call)
        self.assertEqual(combat.count('chars_attachment_chain('), 4)
        self.assertEqual(burning.count('chars_attachment_chain('), 2)
        # The whole skeleton's function is untouched and is what the chain is compared with.
        self.assertEqual((SRC / 'charpose.c').read_text().count('chain'), 0)
        self.assertEqual(combat.count('#include "bone_chain.h"\n'), 1)


if __name__ == '__main__':
    unittest.main()
