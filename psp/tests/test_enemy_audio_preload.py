"""Relevant enemy attacks stay resident without changing live transports."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest
from audio_test_support import command

ROOT = Path(__file__).resolve().parents[2]


class EnemyAudioPreloadTests(unittest.TestCase):
    def test_real_bank_cpu_and_media_engine(self):
        supplied = os.environ.get('JGR_TEST_ASSETS')
        if not supplied:
            self.skipTest('Set JGR_TEST_ASSETS to the prepared asset directory for real-bank coverage')
        assets = Path(supplied).resolve()
        self.assertTrue((assets/'enemyaudio.bin').is_file(), 'JGR_TEST_ASSETS must contain enemyaudio.bin')
        with tempfile.TemporaryDirectory(prefix='jgr-enemy-audio-preload-') as tmp:
            for me in (False, True):
                with self.subTest(media_engine=me):
                    exe = Path(tmp) / ('me' if me else 'cpu')
                    cmd = command('psp/tests/enemy_audio_preload_sanitize.c', exe, me)
                    build = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
                    self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
                    run = subprocess.run([str(exe)], cwd=assets, capture_output=True,
                                         text=True, timeout=45)
                    self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
                    self.assertIn('retirement passed', run.stdout)


if __name__ == '__main__':
    unittest.main()
