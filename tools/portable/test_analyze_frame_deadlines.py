import unittest

from analyze_frame_deadlines import timeline, summarize


class FrameDeadlineTests(unittest.TestCase):
    def sample(self, finish=38000, fence=40000, origin=1000000):
        wrap = lambda n: (origin + n) & 0xffffffff
        return {'frame': 7, 'ticks': 2, 'overlap_ticks': 1,
                'present_us': 50000, 'vblank_us': 9990, 'ge_wait_us': 10,
                'overlap_logic_us': 17000, 'gpu_valid': 1,
                'gpu_begin_us': wrap(400), 'gpu_tail_us': wrap(21000),
                'gpu_finish_us': wrap(finish), 'fence_begin_us': wrap(fence)}

    def test_small_final_wait_does_not_hide_late_gpu(self):
        t = timeline(self.sample())
        self.assertEqual(t['cpu_fence_us'], 40000)
        self.assertEqual(t['finish_observed_us'], 38000)
        self.assertEqual(t['tail_to_finish_us'], 17000)
        r = summarize([t])
        self.assertEqual(r['late_observations_1000us_margin']['both_cpu_and_gpu'], 1)
        self.assertEqual(r['mean_ms']['ge_wait'], .01)

    def test_wrap_keeps_previous_presentation_origin(self):
        self.assertEqual(timeline(self.sample(origin=0xfffffff0)), timeline(self.sample()))

    def test_early_gpu_late_cpu_and_boundary_margin(self):
        r = summarize([timeline(self.sample(finish=23000))])
        self.assertEqual(r['late_observations_0us_margin']['cpu_only'], 1)
        r = summarize([timeline(self.sample(finish=33800))])
        self.assertEqual(r['late_observations_0us_margin']['gpu_finish'], 1)
        self.assertEqual(r['late_observations_1000us_margin']['gpu_finish'], 0)

    def test_fence_wait_can_cross_deadline(self):
        s = self.sample(finish=37000, fence=32000)
        s.update(ge_wait_us=5010, vblank_us=12990)
        r = summarize([timeline(s)])
        self.assertEqual(r['late_observations_0us_margin']['gpu_only'], 1)

    def test_missing_gpu_is_not_zero_or_an_early_observation(self):
        s = self.sample(); s['gpu_valid'] = 0
        r = summarize([timeline(s)])
        self.assertEqual(r['gpu_observations'], 0)
        self.assertNotIn('finish_observed', r['mean_ms'])
        self.assertNotIn('late_observations_0us_margin', r)

    def test_reject_impossible_timeline(self):
        for change in ({'vblank_us': 60000}, {'gpu_finish_us': 1001000},
                       {'gpu_finish_us': 1051000}, {'gpu_begin_us': 999900}):
            with self.subTest(change=change), self.assertRaises(ValueError):
                s = self.sample(); s.update(change); timeline(s)


if __name__ == '__main__':
    unittest.main()
