import math
import unittest

from foreground_reference import PixelState as S, foreground_states, seeded_region


class TestForeground(unittest.TestCase):
    def test_empty_scene_and_noise_boundary(self):
        self.assertEqual(foreground_states([2000, 1950, 2050], [2000]*3, 3, 1, margin_mm=50),
                         (S.BACKGROUND,)*3)

    def test_strict_margin_and_removed_background(self):
        self.assertEqual(foreground_states([1949, 2051], [2000]*2, 2, 1, margin_mm=50),
                         (S.FOREGROUND, S.UNKNOWN))

    def test_invalid_depth_on_either_frame(self):
        invalid = [0, -1, 449, 4501, math.nan, math.inf]
        for current, baseline in ((invalid, [2000]*6), ([2000]*6, invalid)):
            self.assertEqual(foreground_states(current, baseline, 6, 1, margin_mm=50),
                             (S.UNKNOWN,)*6)

    def test_stationary_subject_against_empty_reference(self):
        baseline = [3000]*9
        subject = [3000, 1800, 3000, 1800, 1800, 1800, 3000, 1800, 3000]
        expected = tuple(d == 1800 for d in subject)
        for _ in range(2):
            states = foreground_states(subject, baseline, 3, 3, margin_mm=50)
            self.assertEqual(seeded_region(states, 3, 3, seed_xy=(1, 1)), expected)

    def test_isolated_distractor(self):
        states = foreground_states([1500, 3000, 1700], [3000]*3, 3, 1, margin_mm=50)
        self.assertEqual(seeded_region(states, 3, 1, seed_xy=(0, 0)), (True, False, False))
        self.assertEqual(seeded_region(states, 3, 1, seed_xy=(2, 0)), (False, False, True))

    def test_no_row_wrap_or_diagonal_connection(self):
        states = (S.BACKGROUND, S.FOREGROUND, S.FOREGROUND, S.BACKGROUND)
        self.assertEqual(seeded_region(states, 2, 2, seed_xy=(1, 0)), (False, True, False, False))

    def test_unknown_not_traversed(self):
        states = (S.FOREGROUND, S.UNKNOWN, S.FOREGROUND)
        self.assertEqual(seeded_region(states, 3, 1, seed_xy=(0, 0)), (True, False, False))
        self.assertIsNone(seeded_region(states, 3, 1, seed_xy=(1, 0)))

    def test_no_candidate_on_background(self):
        self.assertIsNone(seeded_region((S.BACKGROUND,), 1, 1, seed_xy=(0, 0)))

    def test_touching_objects_merge_known_limitation(self):
        # Foreground from person and touching chair cannot be distinguished.
        states = foreground_states([1800, 1850], [3000]*2, 2, 1, margin_mm=50)
        self.assertEqual(seeded_region(states, 2, 1, seed_xy=(0, 0)), (True, True))

    def test_native_grid_last_pixel(self):
        n = 512*424
        depth = [3000]*n
        depth[-1] = 1800
        states = foreground_states(depth, [3000]*n, 512, 424, margin_mm=50)
        mask = seeded_region(states, 512, 424, seed_xy=(511, 423))
        self.assertEqual(len(mask), n)
        self.assertEqual(sum(mask), 1)
        self.assertTrue(mask[-1])

    def test_bad_contract(self):
        for margin in (-1, math.nan, math.inf):
            with self.assertRaises(ValueError):
                foreground_states([1000], [1000], 1, 1, margin_mm=margin)
        with self.assertRaises(ValueError):
            foreground_states([1000], [], 1, 1, margin_mm=50)
        with self.assertRaises(ValueError):
            seeded_region((S.FOREGROUND,), 1, 1, seed_xy=(1, 0))
        with self.assertRaises(ValueError):
            seeded_region((3,), 1, 1, seed_xy=(0, 0))


if __name__ == '__main__':
    unittest.main()
