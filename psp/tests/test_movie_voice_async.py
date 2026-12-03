"""A movie's next voice is read by a reader thread while the movie plays on:
real host threads and synthetic ADX files, without game assets."""
from pathlib import Path
import subprocess
import tempfile
import unittest
from audio_test_support import command

ROOT = Path(__file__).resolve().parents[2]


class MovieVoiceAsyncTests(unittest.TestCase):
    def test_reader_lifecycle_cpu_and_media_engine(self):
        with tempfile.TemporaryDirectory(prefix='jgr-movie-voice-') as tmp:
            for me in (False, True):
                with self.subTest(media_engine=me):
                    exe = Path(tmp)/('me' if me else 'cpu')
                    cmd = command('psp/tests/movie_voice_async.c', exe, me)
                    cmd += ['-DJGR_MOVIE_VOICE_ASYNC_TEST']
                    build = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
                    self.assertEqual(build.returncode, 0, build.stdout+build.stderr)
                    run = subprocess.run([str(exe)], cwd=tmp, capture_output=True, text=True, timeout=60)
                    self.assertEqual(run.returncode, 0, run.stdout+run.stderr)
                    self.assertIn('shutdown passed', run.stdout)

    def test_playback_requests_and_polls(self):
        # The movie driver asks for the next voice and goes on; it reads no
        # voice file itself, and a failed read still ends in its error.
        text = (ROOT/'psp/src/endingplay.c').read_text()
        tick = text[text.index('static void tick_movie(EndingPlay *e,unsigned pressed)'):
                    text.index('EndingRequest endingplay_step(')]
        self.assertNotIn('audio_load_movie_voice', tick)
        self.assertEqual(tick.count('audio_request_movie_voice(m->audio_request)'), 1)
        self.assertEqual(tick.count('audio_movie_voice_failed()'), 1)
        self.assertLess(tick.index('movie_step(m,audio_movie_voice_ready());'),
                        tick.index('audio_request_movie_voice(m->audio_request)'))


if __name__ == '__main__':
    unittest.main()
