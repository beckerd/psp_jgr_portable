"""The player's body spheres against an enemy's sphere (enemy_body_sphere_overlap):
pairs clear of touching are decided from the plain squares, the others by the
source's multiply-adds and root (player_body_sphere_overlap). The quick test
must decide every made-up pair as the source's does, the ones within a
rounding step of touching above all."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / 'psp' / 'src'


class BodySphereOverlap(unittest.TestCase):
    def test_shortcuts_decide_as_the_source_test(self):
        results = []
        with tempfile.TemporaryDirectory(prefix='jgr-body-spheres-') as directory:
            for reference in (False, True):
                exe = Path(directory) / ('reference' if reference else 'shortcuts')
                built = subprocess.run([
                    'cc', '-std=gnu11', '-O1', '-g', '-ffp-contract=off', '-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all', '-Wno-unused-function',
                    '-DJGR_PORTABLE_ASSETS=1', '-DJGR_DIAGNOSTICS=0',
                    *(['-DJGR_NO_BODY_BROADPHASE', '-DOVERLAP_REFERENCE'] if reference else []),
                    '-Ipsp/src', '-Ipsp/tests/render_stubs', '-Ipsp/tests/stubs',
                    '-include', 'psp/tests/host_hud_tables.h', 'psp/tests/body_sphere_overlap.c',
                    '-lm', '-o', str(exe)], cwd=ROOT, capture_output=True, text=True)
                self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
                ran = subprocess.run([str(exe)], cwd=directory, capture_output=True, text=True, timeout=600)
                self.assertEqual(ran.returncode, 0, ran.stderr[-2000:])
                counts = ran.stderr.split()
                self.assertEqual(counts[0], 'multiply-adds', ran.stderr[-2000:])
                results.append((ran.stdout.splitlines(), int(counts[1]), int(counts[2])))
        (lines, far, total), (reference_lines, reference_far, reference_total) = results
        self.assertEqual(len(lines), 13)
        for line in lines:
            # every group has pairs that overlap and pairs that do not, but for the cube's own edge
            words = line.split()
            pairs, overlap = int(words[words.index('pairs,') - 1]), int(words[words.index('overlap,') - 1])
            self.assertGreater(pairs, 0, line)
            if not line.startswith('cube edge'):
                self.assertTrue(0 < overlap < pairs, line)
        self.assertEqual(lines, reference_lines)
        # The source's test takes two multiply-adds a pair; the pairs clear of touching take none.
        self.assertEqual(reference_far, 4 * 400000)
        self.assertLess(far * 20, reference_far)
        self.assertLess(total, reference_total)
        print(f'{len(lines)} groups decided alike; multiply-adds anywhere {reference_far} -> {far}, in all {reference_total} -> {total}')

    def test_the_quick_test_keeps_its_guards(self):
        body = (SRC / 'enemy_body_overlap.h').read_text()
        # Only finite offsets within twice the radii and radii of 1 to 2^60 together: the
        # squares cannot overflow, and anything odd takes the source's test. A pair outside
        # that cube gets the source test's own early answer, by the same comparisons.
        self.assertEqual(body.count('if(radius>=1.f && radius<=0x1p60f && isfinite(x) && isfinite(y) && isfinite(z)) {\n'
                                    '        if(fabsf(x)>radius*2.f || fabsf(y)>radius*2.f || fabsf(z)>radius*2.f)return 0;\n'), 1)
        self.assertEqual(body.count('if(plain>limit*1.001f)return 0;'), 1)
        self.assertEqual(body.count('if(plain<limit*.999f)return 1;'), 1)
        self.assertEqual(body.count('return player_body_sphere_overlap(a,b);'), 1)
        # The enemies' contact tests use it; the source's own test stays as it is for everyone else.
        combat = (SRC / 'enemycombat.c').read_text()
        self.assertEqual(combat.count('enemy_body_sphere_overlap('), 4)
        self.assertEqual(combat.count('player_body_sphere_overlap('), 0)
        plain = (SRC / 'player_body.h').read_text()
        self.assertEqual(plain.count('float d=source_fmac(x,x,y*y);d=source_fmac(z,z,d);\n    return a[3]+b[3]>sqrtf(d);'), 1)
        self.assertEqual(plain.count('if(radius>=1.f && radius<=0x1p60f &&\n'
                                     '       isfinite(x) && isfinite(y) && isfinite(z) &&\n'
                                     '       (fabsf(x)>radius*2.f || fabsf(y)>radius*2.f || fabsf(z)>radius*2.f))return 0;'), 1)
        self.assertEqual(plain.count('plain'), 0)

    def test_first_spheres_first(self):
        # The laser, the panel of a lying officer or sniper and the discharge stop at the
        # first sphere that touches, in index order: they ask for the first BODY_FIRST
        # spheres, then for all of them, and go on where the first part ended. That a
        # partial request and then a full one give each sphere exactly as one full request
        # does is player_body_scope.c's exact_geometry.
        combat = (SRC / 'enemycombat.c').read_text()
        self.assertEqual(combat.count('enum {BODY_FIRST=4};'), 1)
        self.assertEqual(combat.count('player_body_geometry(p,part ? 0xfffffu:(1u<<BODY_FIRST)-1u);'), 1)
        self.assertEqual(combat.count('for(int part=0;part<2;part++) {\n'), 3)
        self.assertEqual(combat.count('for(int i=part ? BODY_FIRST:0;i<(part ? 20:BODY_FIRST);i++)'), 2)
        self.assertEqual(combat.count('body_panel_contact(root,spheres+(part ? BODY_FIRST:0),part ? 20-BODY_FIRST:BODY_FIRST)'), 1)
        self.assertEqual(combat.count('return body_panel_first(p,'), 2)
        for name in ('beam_contact', 'electric_contact', 'police_trodden', 'sniper_contact'):
            start = combat.index('static int %s(' % name)
            body = combat[start:combat.index('\n}\n', start)]
            self.assertNotIn('player_body_spheres(', body, name)


if __name__ == '__main__':
    unittest.main()
