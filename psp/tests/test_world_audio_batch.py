"""Crowd sound batches: the same bursts batched and one request at a time give equal tokens, sound state and output."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest
from audio_test_support import command
ROOT = Path(__file__).resolve().parents[2]
class WorldAudioBatch(unittest.TestCase):
    def test_batches_match_single_requests(self):
        assets = os.environ.get('JGR_TEST_ASSETS')
        if not assets:
            self.skipTest('Set JGR_TEST_ASSETS to prepared assets with the world sound banks')
        with tempfile.TemporaryDirectory(prefix='jgr-world-batch-') as tmp:
            for me in (False, True):
                with self.subTest(media_engine=me):
                    exe = Path(tmp)/('me' if me else 'cpu')
                    build = subprocess.run(command('psp/tests/world_audio_batch.c', exe, me), cwd=ROOT, capture_output=True, text=True)
                    self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
                    run = subprocess.run([str(exe)], cwd=assets, capture_output=True, text=True, timeout=300)
                    self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
                    self.assertIn('world sound batches match one request at a time in 3 stages', run.stdout)
if __name__ == '__main__':
    unittest.main()
