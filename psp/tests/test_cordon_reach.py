"""Police cordon markers: the reach of the marker model on a made-up model
and clip, and the draw's use of it."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / 'psp' / 'src'


class CordonReach(unittest.TestCase):
    def test_reach_and_member_spheres(self):
        with tempfile.TemporaryDirectory(prefix='jgr-cordon-reach-') as directory:
            exe = Path(directory) / 'cordon-reach'
            subprocess.run([
                'cc', '-std=gnu11', '-O1', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                '-ffp-contract=off', '-ffunction-sections', '-fdata-sections',
                '-Wl,-dead_strip' if __import__('sys').platform == 'darwin' else '-Wl,--gc-sections',
                '-Ipsp/tests/stubs', '-Ipsp/tests/render_stubs', '-Ipsp/src', 'psp/tests/cordon_reach.c',
                'psp/src/charpose.c', '-lm', '-o', str(exe)], cwd=ROOT, check=True)
            out = subprocess.run([str(exe)], cwd=directory, check=True, capture_output=True, text=True).stdout
        self.assertIn('cordon reach: ok', out)

    def test_the_draw_asks_before_it_builds_a_member(self):
        text = (SRC / 'main.c').read_text()
        # The reach belongs to the loaded bank and the manager's 120 frames (police.c wraps the frame there).
        self.assertEqual(text.count('cordon_reach = cordon_err ? INFINITY : cordon_marker_reach(&cordon, 120);'), 1)
        self.assertIn('if (++P->frame >= 120) P->frame = 0;', (SRC / 'police.c').read_text())
        draw = text[text.index('static void police_draw_cordon('):text.index('static int bgm_stage_idx')]
        ask = 'if (!chars_sphere_visible(m->pos, cordon_member_radius(cordon_reach, m->scl))) continue;'
        self.assertEqual(draw.count(ask), 1)
        self.assertLess(draw.index(ask), draw.index('m_ident(xf);'))
        self.assertEqual(draw.count('chars_draw_one_xf(fx, 0, xf, 0, (float)P->frame);'), 1)
        # The markers are drawn where the view's planes are the renderer's.
        frame = text[text.index('chars_world_frustum(planes);\n', text.index('gfx_raster_scope(ISO_PEDS);') - 4000):]
        self.assertLess(frame.index('police_draw_cordon(&L.police, &cordon);'), frame.index('chars_world_frustum(NULL);'))


if __name__ == '__main__':
    unittest.main()
