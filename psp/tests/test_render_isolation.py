"""Isolation schedule and real GE callback/scissor adapter under host fault cases."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]

class IsolationTests(unittest.TestCase):
    def test_traffic_render_runtime_proof_and_deadlines(self):
        def inspect(tmp):
            import json
            report = tmp/'jgr_traffic_001.txt'
            command = [sys.executable, str(ROOT/'tools/portable/analyze_traffic.py'), str(report)]
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            data = json.loads(result.stdout)
            self.assertTrue(data['analysis']['complete'] and data['analysis']['traffic_test'])
            self.assertEqual(len(data['comparisons']), 2)
            for c in data['comparisons']:
                self.assertEqual(c['saved_ms']['ready'], 2)
                self.assertEqual(c['traffic_work']['before']['drawn_max'], 3)
                self.assertEqual(c['traffic_work']['off']['work_per_frame']['sample_prepares'], 0)
                self.assertEqual(c['traffic_work']['off']['world_ticks_between_samples'], 31)
                self.assertFalse(c['warnings'])
            for slot,reason in [(2,'camera_moved'),(3,'user_cancel'),(4,'frame_mismatch'),(5,'traffic_scope_mismatch'),(6,'context_changed')]:
                self.assertIn('reason='+reason, (tmp/f'jgr_traffic_{slot:03d}.txt').read_text())
            good = report.read_text()
            report.write_text(good.replace('skipped=1', 'skipped=0', 1))
            self.assertNotEqual(subprocess.run(command, capture_output=True).returncode, 0)
            report.write_text(good.replace('frames=0 candidates=0', 'frames=1 candidates=0', 1))
            self.assertNotEqual(subprocess.run(command, capture_output=True).returncode, 0)
            report.write_text(good.replace('world_tick=149', 'world_tick=0', 1))
            self.assertNotEqual(subprocess.run(command, capture_output=True).returncode, 0)
        self.fixture('traffic_runtime', inspect)

    def fixture(self, name, inspect=None, defines=()):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / name
            built = subprocess.run(['cc', '-O1', '-g', '-std=gnu99', '-Wall', '-Wextra', '-Werror',
                '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-Ipsp/src',
                *defines, f'psp/tests/{name}.c', '-lm', '-o', str(exe)], cwd=ROOT, capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            ran = subprocess.run([str(exe)], cwd=tmp, capture_output=True, text=True)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
            self.assertIn('checks passed', ran.stdout)
            if inspect:
                inspect(Path(tmp))

    def test_rival_packet_submission_and_fallback(self):
        self.fixture('rival_probe')

    def test_rival_runtime_packet_proof_and_cancellation(self):
        def inspect(tmp):
            import json
            report = tmp/'jgr_rivals_001.txt'
            command = [sys.executable, str(ROOT/'tools/portable/analyze_rivals.py'), str(report)]
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            data = json.loads(result.stdout)
            self.assertTrue(data['analysis']['rival_test'] and data['analysis']['complete'])
            self.assertEqual(len(data['comparisons']), 2)
            self.assertEqual(sum(w['frames'] for w in data['analysis']['windows']), 192)
            for c in data['analysis']['comparisons']:
                self.assertEqual(c['saved_ms']['gpu_list_lifetime'], 4)
                self.assertFalse(c['warnings'])
            for slot,reason in [(2,'camera_moved'),(3,'user_cancel'),(4,'frame_mismatch'),(5,'rival_scope_mismatch')]:
                self.assertIn('reason='+reason, (tmp/f'jgr_rivals_{slot:03d}.txt').read_text())
            good = report.read_text()
            report.write_text(good.replace('blocked_calls=1', 'blocked_calls=0', 1))
            self.assertNotEqual(subprocess.run(command, capture_output=True).returncode, 0)
            report.write_text(good.replace('handled=1 words=300 batches=20 vertices=1519 triangles=1500 calls=1 direct_draws=0 blocked_calls=0 blocked_draws=0',
                'handled=0 words=0 batches=0 vertices=0 triangles=0 calls=0 direct_draws=20 blocked_calls=0 blocked_draws=0', 1))
            fallback = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(fallback.returncode, 0, fallback.stderr)
            self.assertTrue(any('fallback' in w for c in json.loads(fallback.stdout)['analysis']['comparisons'] for w in c['warnings']))
        self.fixture('rival_runtime', inspect)

    def test_schedule_settling_reverse_order_and_cancellation(self):
        self.fixture('render_isolation')

    def test_gpu_finish_callback_and_category_restoration(self):
        self.fixture('gfx_probe')

    def test_gpu_focus_subpasses_and_restoration(self):
        self.fixture('gfx_probe', defines=['-DJGR_GPU_FOCUS=1', '-DJGR_CITY_SUBMISSION=1'])

    def test_gpu_focus_comprehensive_report_and_failure_recovery(self):
        def inspect(tmp):
            import json
            report=tmp/'jgr_gpu_001.txt'
            command=[sys.executable,str(ROOT/'tools/portable/analyze_gpu_focus.py'),str(report)]
            parsed=subprocess.run(command,capture_output=True,text=True)
            self.assertEqual(parsed.returncode,0,parsed.stderr)
            result=json.loads(parsed.stdout)
            self.assertTrue(result['analysis']['complete'] and result['analysis']['gpu_focus'])
            self.assertEqual(len(result['analysis']['comparisons']),28)
            self.assertEqual(sum(w['frames'] for w in result['analysis']['windows']),1392)
            self.assertEqual(len(result['matched_deadlines']),28)
            self.assertTrue(all(c['target']['frames']==24 for c in result['matched_deadlines']))
            self.assertTrue(all(len(c['gpu_finish_after_previous_swap_reduction_ms'])==2 for c in result['repeated_results']))
            city=next(c for c in result['repeated_results'] if c['name']=='CITY')
            self.assertEqual(city['gpu_list_reduction_ms'],[6.,6.])
            self.assertEqual(city['gpu_finish_after_previous_swap_reduction_ms'],[12.,12.])
            self.assertTrue(all(w['city_submission']['batches_per_frame']==10 for w in result['analysis']['windows']))
            empty=[c for c in result['analysis']['comparisons'] if c['name']=='SPRAY_MIST_BUBBLE']
            self.assertTrue(all(any('not exercised' in s for s in c['warnings']) for c in empty))
            for slot,reason in [(2,'camera_moved'),(3,'user_cancel'),(4,'frame_mismatch'),(5,'gpu_focus_mismatch')]:
                self.assertIn('reason='+reason,(tmp/f'jgr_gpu_{slot:03d}.txt').read_text())
            report.write_text(report.read_text().replace('disabled=144','disabled=143',1))
            self.assertNotEqual(subprocess.run(command,capture_output=True).returncode,0)
        self.fixture('gpu_focus_runtime',inspect)

    def test_city_search_retains_siblings_and_verifies_material_batch_leaves(self):
        self.fixture('city_hunt')

    def test_city_search_runtime_report_and_failure_recovery(self):
        def inspect(tmp):
            parsed = subprocess.run([sys.executable,
                str(ROOT/'tools/portable/analyze_city_hunt.py'),
                str(tmp/'jgr_cityhunt_001.txt')], capture_output=True, text=True)
            self.assertEqual(parsed.returncode, 0, parsed.stdout + parsed.stderr)
            import json
            result = json.loads(parsed.stdout)
            self.assertTrue(result['complete'])
            self.assertTrue(result['final_repeated_above_noise_gate'])
            winner = next(c for c in result['candidates'] if c['node']==result['final_node'])
            self.assertEqual([b['id'] for b in winner['batches']], ['18'])
            self.assertEqual(winner['owners'][0]['object'], '18')
            self.assertIn('reason=camera_moved', (tmp/'jgr_cityhunt_002.txt').read_text())
            self.assertIn('reason=user_cancel', (tmp/'jgr_cityhunt_003.txt').read_text())
            self.assertIn('reason=frame_mismatch', (tmp/'jgr_cityhunt_004.txt').read_text())
            report = tmp/'jgr_cityhunt_001.txt'
            report.write_text(report.read_text().replace('END complete=1', 'END complete=0'))
            broken = subprocess.run([sys.executable, str(ROOT/'tools/portable/analyze_city_hunt.py'),str(report)], capture_output=True)
            self.assertNotEqual(broken.returncode, 0)
        self.fixture('city_hunt_runtime', inspect)

    def test_city_cpu_hypotheses_and_instrumentation_overhead(self):
        def inspect(tmp):
            import json
            report=tmp/'jgr_citycpu_001.txt'
            command=[sys.executable,str(ROOT/'tools/portable/analyze_render_isolation.py'),str(report)]
            parsed=subprocess.run(command,capture_output=True,text=True)
            self.assertEqual(parsed.returncode,0,parsed.stderr)
            result=json.loads(parsed.stdout)
            self.assertTrue(result['complete'] and result['hypothesis_timing'])
            self.assertFalse(result['additional_bypass_savings'])
            self.assertEqual(len(result['hypothesis_results']),4)
            for c in result['hypothesis_results']:
                self.assertEqual(c['target_mean_ms'],3.5 if c['name']=='CLIP_TIMING' else 2)
                self.assertEqual(c['instrumentation_delta_ms']['before_vblank'],.5)
                self.assertFalse(c['warnings'])
            for w in result['windows']:
                self.assertEqual(w['city_submission']['batches_per_frame'],10)
                if not w['mask']:self.assertEqual(w['hypothesis']['clock_reads_per_frame'],0)
            for slot,reason in [(2,'camera_moved'),(3,'user_cancel'),(4,'frame_mismatch'),(5,'profile_mismatch')]:
                self.assertIn('reason='+reason,(tmp/f'jgr_citycpu_{slot:03d}.txt').read_text())
            report.write_text(report.read_text().replace('geometry_us=3000','geometry_us=3001',1))
            self.assertNotEqual(subprocess.run(command,capture_output=True).returncode,0)
        self.fixture('city_hypotheses_runtime',inspect)

    def test_city_submission_comparison_and_failure_recovery(self):
        def inspect(tmp):
            import json
            report=tmp/'jgr_citysubmit_001.txt'
            parsed=subprocess.run([sys.executable,str(ROOT/'tools/portable/analyze_render_isolation.py'),str(report)],capture_output=True,text=True)
            self.assertEqual(parsed.returncode,0,parsed.stderr)
            result=json.loads(parsed.stdout)
            self.assertTrue(result['complete'])
            self.assertEqual(sum(w['frames'] for w in result['windows']),320)
            self.assertEqual(len(result['comparisons']),4)
            self.assertEqual(len(result['additional_bypass_savings']),2)
            for c in result['additional_bypass_savings']:
                self.assertEqual(c['additional_savings_ms']['before_vblank'],5)
                self.assertEqual(c['additional_cpu_savings_ms']['city'],4)
                self.assertFalse(c['warnings'])
            for slot,reason in [(2,'camera_moved'),(3,'user_cancel'),(4,'frame_mismatch'),(5,'submission_mismatch')]:
                self.assertIn('reason='+reason,(tmp/f'jgr_citysubmit_{slot:03d}.txt').read_text())
            report.write_text(report.read_text().replace('batches=0','batches=1',1))
            corrupt=subprocess.run([sys.executable,str(ROOT/'tools/portable/analyze_render_isolation.py'),str(report)],capture_output=True)
            self.assertNotEqual(corrupt.returncode,0)
        self.fixture('city_submission_runtime',inspect)

    def test_live_collector_writes_reports_after_measurement_only(self):
        def inspect(tmp):
            parsed = subprocess.run([sys.executable,
                str(ROOT/'tools/portable/analyze_render_isolation.py'),
                str(tmp/'jgr_isolation_001.txt')], capture_output=True, text=True)
            self.assertEqual(parsed.returncode, 0, parsed.stdout + parsed.stderr)
            import json
            result = json.loads(parsed.stdout)
            self.assertTrue(result['complete'])
            self.assertEqual(len(result['comparisons']), 10)
            self.assertEqual(sum(w['frames'] for w in result['windows']), 352)
            self.assertTrue(all(w['gpu_valid_samples']==16 for w in result['windows']))
            self.assertIn('reason=user_cancel', (tmp/'jgr_isolation_002.txt').read_text())
            self.assertIn('reason=frame_mismatch', (tmp/'jgr_isolation_003.txt').read_text())
            self.assertIn('reason=context_changed', (tmp/'jgr_isolation_004.txt').read_text())
        self.fixture('isolation_runtime', inspect)

if __name__ == '__main__':
    unittest.main()
