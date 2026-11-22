"""Fault-inject the production callback and audio ME recovery transport."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from audio_test_support import command

ROOT = Path(__file__).resolve().parents[2]

class AudioMeRetryTests(unittest.TestCase):
    def test_decode_completion_and_cancellation(self):
        with tempfile.TemporaryDirectory(prefix='jgr-decode-wait-') as tmp:
            exe = Path(tmp) / 'decode-wait'
            subprocess.run(['cc', '-std=c99', '-Wall', '-Werror', '-Ipsp/tests/audio_stubs',
                            'psp/tests/audio_decode_wait.c', '-o', str(exe)], cwd=ROOT, check=True)
            subprocess.run([str(exe)], check=True)

    def test_music_ring_reads(self):
        with tempfile.TemporaryDirectory(prefix='jgr-music-ring-') as tmp:
            exe = Path(tmp) / 'music-ring'
            for me, diagnostics in ((False, 0), (True, 0), (True, 1)):
                cmd = command('psp/tests/audio_stream_ring.c', exe, me)
                cmd[cmd.index('-DJGR_DIAGNOSTICS=0')] = f'-DJGR_DIAGNOSTICS={diagnostics}'
                build = subprocess.run(cmd, cwd=ROOT,
                                       capture_output=True, text=True)
                self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
                subprocess.run([str(exe)], cwd=ROOT, check=True)

    def test_recovery_and_callback_state(self):
        assets = os.environ.get('JGR_TEST_ASSETS')
        if not assets:
            self.skipTest('Set JGR_TEST_ASSETS for the real audio tables and world bank')
        with tempfile.TemporaryDirectory(prefix='jgr-audio-retry-') as tmp:
            for diagnostics in (0, 1):
                exe = Path(tmp) / f'retry-{diagnostics}'
                cmd = command('psp/tests/audio_me_retry.c', exe, True)
                cmd[cmd.index('-DJGR_DIAGNOSTICS=0')] = f'-DJGR_DIAGNOSTICS={diagnostics}'
                cmd += ['psp/src/reverb_job.c']
                build = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
                self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
                for case in ('retry', 'startup', 'bad_reply', 'quarantine', 'fence_cpu', 'suspend', 'exit', 'dry', 'resize', 'idle'):
                    with self.subTest(diagnostics=diagnostics, case=case):
                        run = subprocess.run([str(exe), case], cwd=assets, capture_output=True, text=True, timeout=60)
                        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
                        self.assertIn(f'audio retry {case} passed', run.stdout)
                        print(f'diagnostics={diagnostics}: {run.stdout.strip()}')

if __name__ == '__main__':
    unittest.main()
