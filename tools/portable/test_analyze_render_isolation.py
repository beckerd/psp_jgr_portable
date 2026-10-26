import tempfile
import unittest
from pathlib import Path
import analyze_render_isolation as capture

class IsolationAnalysisTests(unittest.TestCase):
    def fixture(self, missing_gpu=False, cancelled=False):
        text=['JGR_RENDER_ISOLATION version=1 build=test reason='+('user_cancel' if cancelled else 'complete')+' completed='+str(int(not cancelled))+' windows=22 samples=16',
              'METHOD suppression=scissor_1x1','HEALTH me=1 audio=1']
        for window,mask in enumerate(capture.MASKS[:3] if cancelled else capture.MASKS):
            text.append(f'WINDOW index={window} mask={mask} name={mask} round={window//11} frames=16 player=1,2,3 eye=1,2,4 forward=0,0,-1 player_drift=0 eye_drift=0 angle_drift=0 stage_triangles=1600 stage_draws=160 ped_drawn=16')
            for i in range(16):
                before=35000 if mask else 39000
                text.append(f'SAMPLE window={window} frame={window*22+i} ticks=1 overlap_ticks=1 present_us=50000 logic_us=10000 submit_us=20000 overlap_logic_us=10000 ge_wait_us=100 vblank_us={50000-before} gpu_begin_us=4294967280 gpu_tail_us=10 gpu_finish_us=20 gpu_valid={int(not missing_gpu)} fence_begin_us=30 player_us=5000 traffic_us=1000 contacts_us=200')
        text.append('END complete=1')
        return '\n'.join(text)

    def parse(self, text):
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp)/'report.txt';p.write_text(text);return capture.analyze(p)

    def test_flat_fps_can_still_save_time_and_clock_wrap(self):
        result=self.parse(self.fixture());self.assertEqual(len(result['comparisons']),10)
        for c in result['comparisons']:
            self.assertEqual(c['saved_ms']['before_vblank'],4)
            self.assertEqual(c['saved_ms']['present'],0)
        self.assertAlmostEqual(result['windows'][0]['mean_ms']['gpu_list_lifetime'],.036)
        self.assertAlmostEqual(result['windows'][0]['mean_ms']['gpu_finish_lead_at_fence'],.010)

    def test_missing_callbacks_and_cancelled_reports_are_explicit(self):
        result=self.parse(self.fixture(missing_gpu=True,cancelled=True))
        self.assertFalse(result['complete']);self.assertEqual(len(result['comparisons']),1)
        self.assertTrue(result['comparisons'][0]['warnings'])
        self.assertNotIn('gpu_list_lifetime',result['windows'][0]['mean_ms'])

    def test_reject_corrupt_or_truncated_results(self):
        for text in [self.fixture().replace('END complete=1','END complete=0'),
                     self.fixture().replace('WINDOW index=1 mask=1','WINDOW index=1 mask=2'),
                     self.fixture().replace('frames=16','frames=15',1)]:
            with self.assertRaises(ValueError):self.parse(text)

if __name__=='__main__':unittest.main()
