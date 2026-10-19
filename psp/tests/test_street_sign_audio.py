"""Shibuya banner sound: resident real-bank playback and ME worker routing."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest
from audio_test_support import command
ROOT = Path(__file__).resolve().parents[2]
class StreetSignAudio(unittest.TestCase):
    def test_real_bank_without_gameplay_file_reads_or_allocations(self):
        assets = os.environ.get('JGR_TEST_ASSETS')
        if not assets:
            self.skipTest('Set JGR_TEST_ASSETS to prepared assets including banner sequence mask')
        with tempfile.TemporaryDirectory(prefix='jgr-sign-audio-') as tmp:
            for me in (False, True):
                with self.subTest(media_engine=me):
                    exe = Path(tmp)/('me' if me else 'cpu')
                    subprocess.run(command('psp/tests/street_sign_audio_sanitize.c',exe,me),cwd=ROOT,check=True,capture_output=True)
                    run = subprocess.run([str(exe)],cwd=assets,capture_output=True,text=True,timeout=45)
                    self.assertEqual(run.returncode,0,run.stdout+run.stderr)
                    self.assertIn('lifetime and suspend passed',run.stdout)
if __name__=='__main__':unittest.main()
