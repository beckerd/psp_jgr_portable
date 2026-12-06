"""The packet pool takes pages nobody has drawn from for a while before pages
in recent use (made-up packets), and the frame marks what it drew from."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / 'psp' / 'src'


class PacketPool(unittest.TestCase):
    def test_choice_of_pages(self):
        with tempfile.TemporaryDirectory(prefix='jgr-packet-pool-') as directory:
            exe = Path(directory) / 'packet-pool'
            built = subprocess.run([
                'cc', '-O1', '-g', '-std=gnu99', '-ffp-contract=off', '-fsanitize=address,undefined',
                '-fno-sanitize-recover=all', '-ffunction-sections', '-fdata-sections',
                '-Wl,-dead_strip' if sys.platform == 'darwin' else '-Wl,--gc-sections',
                '-DJGR_PORTABLE_ASSETS=1', '-DJGR_DIAGNOSTICS=0', '-Ipsp/src', '-Ipsp/tests/stubs',
                '-Ipsp/tests/render_stubs', '-include', 'psp/tests/host_hud_tables.h',
                'psp/tests/packet_pool.c', 'psp/src/charpose.c', 'psp/src/ped_render_job.c',
                'psp/src/pedestrian_me.c', '-lm', '-o', str(exe)], cwd=ROOT, capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            out = subprocess.run([str(exe)], cwd=directory, check=True, capture_output=True, text=True).stdout
        self.assertIn('packet pool: ok', out)

    def test_the_frame_marks_before_it_clears_the_pins(self):
        text = (SRC / 'charanim.c').read_text()
        begin = text[text.index('void chars_frame_begin(void)'):]
        begin = begin[:begin.index('\n}\n')]
        self.assertEqual(begin.count('    packet_pages_frame();\n    memset(ge_packet_pinned,0,sizeof ge_packet_pinned);\n'), 1)
        self.assertEqual(text.count('memset(ge_packet_pinned,0,sizeof ge_packet_pinned);'), 1)
        # The last step is the ring rule; the steps before it only narrow the choice.
        self.assertEqual(text.count('static const unsigned short packet_idle_steps[4]={600,120,20,0};'), 1)

    def test_the_marks_are_charged_to_the_renderer_arena(self):
        arena = (SRC / 'gfx.c').read_text()
        self.assertEqual(arena.count('#define CHAR_GE_PACKET_USED_BYTES (CHAR_GE_PACKET_BYTES/256u*2u)\n'), 1)
        self.assertEqual(arena.count(
            '#define WORLD_LIST_BYTES (2u*1024u*1024u-CHAR_GE_PACKET_BYTES-CHAR_GE_PACKET_EXTRA_BYTES-CHAR_GE_PACKET_USED_BYTES-'), 1)
        self.assertIn('static unsigned short ge_packet_used[GE_PACKET_PAGES],packet_frame;', (SRC / 'charanim.c').read_text())


if __name__ == '__main__':
    unittest.main()
