"""The sleeping wait for the sound mix on the second processor: its two rules
on made-up job lengths, and where the wait uses them."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / 'psp' / 'src'


class MePace(unittest.TestCase):
    def test_rules_on_made_up_jobs(self):
        with tempfile.TemporaryDirectory(prefix='jgr-me-pace-') as directory:
            exe = Path(directory) / 'me-pace'
            subprocess.run([
                'cc', '-std=gnu11', '-O1', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                '-Ipsp/src', 'psp/tests/me_pace.c', '-o', str(exe)], cwd=ROOT, check=True)
            out = subprocess.run([str(exe)], cwd=directory, check=True, capture_output=True, text=True).stdout
        self.assertIn('me pace: ok', out)

    def test_the_mix_waits_this_way_and_nothing_else_does(self):
        me = (SRC / 'me.c').read_text()
        wait = me[me.index('static int wait_done('):me.index('int me_result(void)')]
        # The sleep comes before the first look, inside the time the wait records.
        self.assertLess(wait.index('unsigned start=sceKernelGetSystemTimeLow()'), wait.index('ahead=me_pace_ahead(*expected_us);'))
        self.assertLess(wait.index('if(ahead)sceKernelDelayThread(ahead);'), wait.index('while(!shared->done'))
        self.assertIn('if(ahead>=timeout_us)ahead=0;', wait)
        self.assertIn('if(expected_us)*expected_us=me_pace_next(*expected_us,ahead,looked,elapsed);', wait)
        self.assertEqual(wait.count('int me_wait(unsigned timeout_us){return wait_done(timeout_us,NULL);}'), 1)
        self.assertEqual(wait.count('int me_wait_paced(unsigned timeout_us,unsigned *expected_us){return wait_done(timeout_us,expected_us);}'), 1)
        audio = (SRC / 'audio_me.c').read_text()
        self.assertEqual(audio.count('int waited=submitted ? 0:me_wait_paced(timeout,&mix_expected_us);'), 1)
        self.assertEqual(audio.count('me_wait_paced('), 1)
        # The echo-only job and the start-up pings keep the plain wait.
        self.assertEqual(audio.count('!me_wait(18000u)'), 1)
        self.assertEqual(me.count('me_wait_paced('), 1)


if __name__ == '__main__':
    unittest.main()
