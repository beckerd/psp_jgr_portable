import tempfile
import unittest
from pathlib import Path
import analyze_view_capture as capture


def report(interval, detailed_interval):
    text = ['JGR_VIEW_CAPTURE version=2 build=test',
            'CAPTURE request_frame=40',
            'CONTEXT stage=1 mission=TEST set=0 cull=0 wire=0 vsync=1',
            'CAMERA eye=1,2,3 forward=0,0,1 player=0,0,0',
            'SPIKE_STAGE_OBJECT id=7 eligible=1']
    for i in range(1, 51):
        level = 0 if i <= 40 else 1 if i <= 42 else 2
        elapsed = interval if not level else detailed_interval
        text += [f'HISTORY frame={i} present_us={elapsed} logic_us=10000 submit_us=20000 '
                 'ge_us=50 vblank_us=5000 log_us=0 stage_tris=6000 stage_draws=300 '
                 'player=0,0,0 eye=1,2,3',
                 f'HISTORY_VIEW frame={i} level={level} ticks=1 ped_wait_us=10 '
                 'render_wait_us=20 traffic_wait_us=5 forward=0,0,1',
                 f'HISTORY_CPU frame={i} city=6000 player=8000',
                 f'HISTORY_PLAYER frame={i} remainder=4000',
                 f'HISTORY_PROPS frame={i} traffic=1000']
    return '\n'.join(text+['END complete=1'])+'\n'


class ViewAnalysisTests(unittest.TestCase):
    def test_separates_baseline_warmup_and_detail(self):
        with tempfile.TemporaryDirectory() as tmp:
            a,b=Path(tmp)/'slow.txt',Path(tmp)/'fast.txt'
            a.write_text(report(50000,100000));b.write_text(report(33333,66666))
            result=capture.compare(a,b)
            self.assertEqual(result['first']['baseline']['frames'],32)
            self.assertEqual(result['first']['detailed']['frames'],8)
            self.assertEqual(result['first']['baseline']['fps'],20)
            self.assertEqual(result['first']['detailed']['fps'],10)
            self.assertAlmostEqual(result['second']['baseline']['fps'],30,places=3)
            self.assertEqual(result['first']['baseline']['cpu_ms']['city'],6)
            self.assertEqual(result['first']['baseline']['max_camera_angle_from_last_degrees'],0)
            self.assertTrue(result['same_build'])
            self.assertFalse(result['first']['screenshot_complete'])
            self.assertEqual(result['city_objects_only_first'],[])
            self.assertFalse(result['me_path_active_in_both'])

    def test_me_off_captures_are_not_a_valid_me_comparison(self):
        with tempfile.TemporaryDirectory() as tmp:
            a,b=Path(tmp)/'slow.txt',Path(tmp)/'fast.txt'
            active='ME_SUBMITTED available=1\nAUDIO_SUBMITTED enabled=1\n'
            a.write_text(active+report(50000,50000));b.write_text(active+report(33333,33333))
            self.assertTrue(capture.compare(a,b)['me_path_active_in_both'])
            b.write_text(active.replace('available=1','available=0')+report(33333,33333))
            self.assertFalse(capture.compare(a,b)['me_path_active_in_both'])

    def test_partial_capture_rejected(self):
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp)/'partial.txt';p.write_text(report(50000,50000).replace('END complete=1',''))
            with self.assertRaisesRegex(ValueError,'Incomplete'):
                capture.capture(p)


if __name__ == '__main__':
    unittest.main()
