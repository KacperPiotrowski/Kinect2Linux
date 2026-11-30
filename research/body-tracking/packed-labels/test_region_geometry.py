"""Independent geometric descriptors, not a person classifier."""
from dataclasses import dataclass
from math import isfinite, fsum
import unittest


@dataclass(frozen=True)
class RegionGeometry:
    region_id: int
    sample_count: int
    centroid_m: tuple
    minimum_m: tuple
    maximum_m: tuple

    @property
    def extent_m(self):
        return tuple(hi - lo for lo, hi in zip(self.minimum_m, self.maximum_m))


def describe_regions(labels, points_m):
    """Describe labeled, calibrated camera-space samples in meters.

    Label 0 is ignored; positive labels are temporary region IDs. Positive
    labels require finite 3D samples with positive Z. No person labels,
    floor alignment, calibration or missing-point imputation is inferred.
    Extents describe visible samples, not the complete physical object.
    """
    if len(labels) != len(points_m):
        raise ValueError("one point per label required")
    groups = {}
    for label, point in zip(labels, points_m):
        if type(label) is not int or label < 0:
            raise ValueError("expected nonnegative integer region ID")
        if label == 0:
            continue
        if (point is None or len(point) != 3 or
                any(not isfinite(v) for v in point) or point[2] <= 0):
            raise ValueError("labeled sample requires valid camera-space point")
        groups.setdefault(label, []).append(point)
    result = []
    for label, points in sorted(groups.items()):
        axes = tuple(zip(*points))
        n = len(points)
        result.append(RegionGeometry(label, n,
                                     tuple(fsum(axis) / n for axis in axes),
                                     tuple(min(axis) for axis in axes),
                                     tuple(max(axis) for axis in axes)))
    return tuple(result)


class TestRegionGeometry(unittest.TestCase):
    def test_empty_scene(self):
        self.assertEqual(describe_regions([0, 0], [None, None]), ())
        self.assertEqual(describe_regions([], []), ())

    def test_centroid_and_extent(self):
        r, = describe_regions([7, 7], [(-0.25, -0.5, 2), (0.25, 1, 2.25)])
        self.assertEqual(r.region_id, 7)
        self.assertEqual(r.sample_count, 2)
        self.assertEqual(r.centroid_m, (0, 0.25, 2.125))
        self.assertEqual(r.extent_m, (0.5, 1.5, 0.25))

    def test_separate_regions(self):
        regions = describe_regions([9, 0, 2, 9], [(1, 0, 2), None, (-1, 0, 3), (2, 0, 2)])
        self.assertEqual([r.region_id for r in regions], [2, 9])
        self.assertEqual([r.sample_count for r in regions], [1, 2])
        self.assertEqual(regions[0].extent_m, (0, 0, 0))

    def test_translation_invariance_of_extent(self):
        a, = describe_regions([1, 1], [(0, 0, 1), (0.5, 1.5, 1.25)])
        b, = describe_regions([1, 1], [(0, 0, 3), (0.5, 1.5, 3.25)])
        self.assertEqual(a.extent_m, b.extent_m)
        self.assertEqual(b.centroid_m[2] - a.centroid_m[2], 2)

    def test_wall_vs_narrow_region(self):
        wall, narrow = describe_regions([1, 1, 2, 2],
                                        [(-2, 0, 2), (2, 2, 2),
                                         (-0.25, 0, 1), (0.25, 1.5, 1.25)])
        self.assertGreater(wall.extent_m[0], narrow.extent_m[0])
        self.assertEqual(wall.extent_m[2], 0)

    def test_shape_ambiguity(self):
        # Distinct point sets can have identical coarse descriptors.
        a, = describe_regions([1, 1], [(-0.25, 0, 2), (0.25, 1.5, 2)])
        b, = describe_regions([1, 1], [(0.25, 0, 2), (-0.25, 1.5, 2)])
        self.assertEqual(a, b)

    def test_partial_visibility(self):
        full, = describe_regions([1, 1], [(0, 0, 2), (0, 1.5, 2)])
        partial, = describe_regions([1], [(0, 1.5, 2)])
        self.assertLess(partial.extent_m[1], full.extent_m[1])

    def test_invalid_contract(self):
        for labels, points in [([1], []), ([-1], [(0, 0, 1)]),
                               ([1], [None]), ([1], [(0, 0, 0)]),
                               ([1], [(float('nan'), 0, 1)])]:
            with self.subTest(labels=labels, points=points):
                with self.assertRaises(ValueError):
                    describe_regions(labels, points)


if __name__ == '__main__':
    unittest.main()
