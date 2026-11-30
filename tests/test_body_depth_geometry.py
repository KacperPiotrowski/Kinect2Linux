"""Offline M1 reference for organized, already-undistorted depth geometry.

Not a production mapper. Camera X right, Y down, Z forward; metres.
Pixel centres follow upstream libfreenect2 getPointXYZ (index + 0.5).
The 450..4500 mm gate matches the existing snapshot tool, not all sensors.
"""
import math
import unittest


def organized_xyz(depth_mm, width, height, fx, fy, cx, cy):
    if (type(width) is not int or type(height) is not int or
            width <= 0 or height <= 0 or len(depth_mm) != width * height):
        raise ValueError("invalid frame dimensions")
    if not all(map(math.isfinite, (fx, fy, cx, cy))) or fx <= 0 or fy <= 0:
        raise ValueError("invalid camera intrinsics")
    result = []
    for i, d in enumerate(depth_mm):
        if not math.isfinite(d) or not 450 <= d <= 4500:
            result.append(None)
            continue
        row, col = divmod(i, width)
        z = d / 1000
        result.append(((col + 0.5 - cx) / fx * z,
                       (row + 0.5 - cy) / fy * z, z))
    return tuple(result)


class TestBodyDepthGeometry(unittest.TestCase):
    def test_optical_axis_and_units(self):
        self.assertEqual(organized_xyz([1500.5], 1, 1, 400, 400, .5, .5),
                         ((0, 0, 1.5005),))

    def test_axes_and_pixel_centres(self):
        self.assertEqual(organized_xyz([2000]*4, 2, 2, 2, 4, 1, 1),
                         ((-.5, -.25, 2), (.5, -.25, 2),
                          (-.5, .25, 2), (.5, .25, 2)))

    def test_invalid_samples_keep_positions(self):
        depth = [1000, 0, -1, math.nan, math.inf, -math.inf, 2000]
        points = organized_xyz(depth, 7, 1, 10, 10, .5, .5)
        self.assertEqual(points[0], (0, 0, 1))
        self.assertEqual(points[1:6], (None,)*5)
        self.assertEqual(points[6], (1.2, 0, 2))

    def test_range_gate(self):
        points = organized_xyz([449.9, 450, 4500, 4500.1], 4, 1, 10, 10, 2, .5)
        self.assertEqual(tuple(None if p is None else p[2] for p in points),
                         (None, .45, 4.5, None))

    def test_reprojection(self):
        fx, fy, cx, cy = 365.2, 366.7, 1.1, .8
        for i, p in enumerate(organized_xyz([500, 1300, 2999, 4500], 2, 2, fx, fy, cx, cy)):
            x, y, z = p
            self.assertAlmostEqual(fx*x/z + cx, i % 2 + .5)
            self.assertAlmostEqual(fy*y/z + cy, i // 2 + .5)

    def test_planar_wall_metric_width(self):
        for depth, width_px, expected_m in [(1000, 101, .25), (2000, 51, .25)]:
            points = organized_xyz([depth]*width_px, width_px, 1, 400, 400, .5, .5)
            self.assertAlmostEqual(points[-1][0] - points[0][0], expected_m)

    def test_native_grid_last_pixel(self):
        depth = [0]*(512*424)
        depth[-1] = 2000
        points = organized_xyz(depth, 512, 424, 400, 400, 256, 212)
        self.assertEqual(len(points), 217088)
        self.assertIsNone(points[-2])
        self.assertAlmostEqual(points[-1][0], 1.2775)
        self.assertAlmostEqual(points[-1][1], 1.0575)
        self.assertEqual(points[-1][2], 2)

    def test_invalid_calibration_and_shape(self):
        for args in [(0, 1, 1, 1, 0, 0), (2, 1, 1, 1, 0, 0),
                     (1, 1, 0, 1, 0, 0), (1, 1, 1, -1, 0, 0),
                     (1, 1, math.nan, 1, 0, 0), (1, 1, 1, 1, math.inf, 0)]:
            with self.subTest(args=args), self.assertRaises(ValueError):
                organized_xyz([1000], *args)


if __name__ == '__main__':
    unittest.main()
