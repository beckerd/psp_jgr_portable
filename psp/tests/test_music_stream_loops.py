"""Compare the reader's first and repeated PCM, through its CPU and ME paths."""
from pathlib import Path
import os
import struct
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class StreamLoops(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.temp.cleanup)
        cls.work = Path(cls.temp.name)
        cls.player = cls.work / 'stream-loop'
        subprocess.run(['cc', '-std=c11', '-O2', '-ffp-contract=off',
                        '-D_POSIX_C_SOURCE=200809L', '-DJGR_AUDIO_DECODE_TEST',
                        '-DJGR_PORTABLE_ASSETS=1', '-DJGR_DIAGNOSTICS=0',
                        '-Ipsp/tests/audio_stubs', '-Ipsp/src',
                        'psp/tests/stream_loop.c', '-lm', '-o', str(cls.player)],
                       cwd=ROOT, check=True)

    def check_file(self, path):
        for me in ('0', '1'):
            run = subprocess.run([str(self.player), path.name, me], cwd=path.parent,
                                 timeout=60, capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            print(run.stdout, end='')

    def test_loop_inside_decode_request(self):
        # Mid-block loop end and a predictor with a nonzero history at entry.
        size = 19003
        start = 4832
        header = bytearray(64)
        struct.pack_into('>HHBBBBIIHBB', header, 0, 0x8000, 60, 3, 18, 4,
                         2, 44100, size, 500, 3, 0)
        struct.pack_into('>IIII', header, 0x18, 1, start, 0, size - 2)
        block = bytes.fromhex('0045') + bytes.fromhex('13df' * 8)
        path = self.work / 'loop.adx'
        path.write_bytes(header + block * (2 * ((size + 31) // 32)))
        self.check_file(path)

    def test_all_authored_stream_loops(self):
        assets = os.environ.get('JGR_TEST_ASSETS')
        if not assets:
            self.skipTest('Set JGR_TEST_ASSETS for Dreamcast music')
        tracks = []
        for path in sorted((Path(assets).resolve() / 'adx').glob('*.ADX')):
            with path.open('rb') as stream:
                header = stream.read(64)
            if header[18] == 3 and struct.unpack_from('>I', header, 0x18)[0]:
                tracks.append(path)
        self.assertEqual(len(tracks), 8)
        for path in tracks:
            with self.subTest(track=path.name):
                self.check_file(path)
