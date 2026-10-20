"""Sign selection must prove an entire front layer, not its backing/reverse."""
import unittest
import numpy as np
from pink_sign_depth_assets import backed


class SignCoverage(unittest.TestCase):
    def test_axis_and_orientation(self):
        face = np.array([[0, 0, .05], [10, 0, .05], [0, 10, .05]], float)
        support = face - [0, 0, .05]
        for shift in range(3):
            f, s = np.roll(face, shift, axis=1), np.roll(support, shift, axis=1)
            self.assertTrue(backed(f, [s]))
            self.assertFalse(backed(s, [f]))
            self.assertFalse(backed(f, [s[::-1]]))
            self.assertFalse(backed(f, [f]))
            self.assertFalse(backed(f + np.roll([0, 0, 1], shift), [s]))

    def test_union_and_missing_piece(self):
        face = np.array([[0, 0, .05], [10, 0, .05], [0, 10, .05]], float)
        a = np.array([[0, 0, 0], [10, 0, 0], [0, 5, 0]], float)
        b = np.array([[0, 5, 0], [10, 0, 0], [0, 10, 0]], float)
        self.assertTrue(backed(face, [a, b]))
        self.assertFalse(backed(face, [a]))


if __name__ == '__main__':
    unittest.main()
