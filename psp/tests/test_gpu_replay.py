"""Retained GE list/controller fault tests plus report validity checks."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class ReplayTests(unittest.TestCase):
    def test_submit_observed_once(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'submit'
            subprocess.run(['cc', '-O1', '-std=gnu99', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-Ipsp/src',
                            'psp/tests/gpu_replay_submit.c', '-o', str(exe)], cwd=ROOT, check=True)
            subprocess.run([str(exe)], check=True, capture_output=True)

    def test_backend_and_controller(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'replay'
            build = subprocess.run(['cc', '-O1', '-g', '-std=gnu99', '-Wall', '-Wextra', '-Werror',
                '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-Ipsp/src',
                'psp/tests/gpu_replay.c', '-lm', '-o', str(exe)], cwd=ROOT, capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(exe)], cwd=tmp, capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('checks passed', run.stdout)
            sys.path.insert(0, str(ROOT / 'tools/portable'))
            from analyze_gpu_replay import capture, compare
            result = capture(Path(tmp) / 'jgr_replay_001.txt')
            self.assertEqual(result['live']['fps'], 20)
            self.assertEqual(result['prepared_full_ms']['median'], 13.1)
            self.assertEqual([p['increment_estimate_ms'] for p in result['prefixes']], [None, 6.4, 3.6, 3.0])
            for slot in (2, 3):
                with self.assertRaises(ValueError):
                    capture(Path(tmp) / f'jgr_replay_{slot:03d}.txt')
            for old, new in [('commands_after=', 'bad_commands_after='), ('mismatches=0', 'mismatches=1'),
                             ('samples=8', 'samples=7'), ('round=1 sample=3', 'round=0 sample=3'),
                             ('gpu_valid=1', 'gpu_valid=0'), ('me=1 audio=1', 'me=0 audio=1')]:
                text = (Path(tmp) / 'jgr_replay_001.txt').read_text()
                broken = Path(tmp) / 'bad.txt'; broken.write_text(text.replace(old, new, 1))
                with self.assertRaises((ValueError, KeyError)):
                    capture(broken)
            self.assertEqual(compare(result, result)['prepared_full_gap_ms'], 0)
            text = (Path(tmp) / 'jgr_replay_001.txt').read_text()
            lines = []
            for line in text.splitlines():
                if line.startswith('LIVE '):
                    line = line.replace('present_us=50000', 'present_us=33367').replace('vblank_us=10000', 'vblank_us=9367')
                    line = line.replace('fence_begin_us=40000', 'fence_begin_us=24000').replace('gpu_finish_us=38000', 'gpu_finish_us=23000')
                if line.startswith('EXECUTION '):
                    line = line.replace('full_us=13100', 'full_us=9100').replace(' us=6500', ' us=4500')
                    line = line.replace(' us=10100', ' us=6100').replace(' us=13100', ' us=9100')
                lines.append(line)
            fast = Path(tmp) / 'fast.txt'; fast.write_text('\n'.join(lines))
            paired = compare(result, capture(fast))
            self.assertEqual(paired['live_finish_gap_ms'], 15)
            self.assertEqual(paired['prepared_full_gap_ms'], 4)
            self.assertEqual(paired['scope_increment_gap_estimates_ms']['city/none'], 4)


if __name__ == '__main__':
    unittest.main()
