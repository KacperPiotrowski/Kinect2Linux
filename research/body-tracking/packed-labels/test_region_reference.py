"""Independent depth connectivity experiment; not a person detector."""
from collections import deque
import unittest


def connected_regions(depth_mm, width, height):
    """Return row-major component IDs (0 = invalid), starting at 1.

    Independent model: valid 1..4500 mm; four-neighbor undirected edges.
    For each edge the later row-major sample supplies the 4% reference.
    Integer arithmetic defines an exact strict threshold for this model;
    it is not a claim of equivalence to the original float/flag logic.
    """
    if width <= 0 or height <= 0 or len(depth_mm) != width * height:
        raise ValueError("invalid dimensions")
    if any(type(d) is not int or not 0 <= d <= 65535 for d in depth_mm):
        raise ValueError("expected uint16 depth samples")
    labels = [0] * len(depth_mm)
    count = 0
    for start, depth in enumerate(depth_mm):
        if labels[start] or not 1 <= depth <= 4500:
            continue
        count += 1
        labels[start] = count
        pending = deque([start])
        while pending:
            i = pending.popleft()
            x, y = i % width, i // width
            neighbors = []
            if x: neighbors.append(i - 1)
            if x + 1 < width: neighbors.append(i + 1)
            if y: neighbors.append(i - width)
            if y + 1 < height: neighbors.append(i + width)
            for j in neighbors:
                if labels[j] or not 1 <= depth_mm[j] <= 4500:
                    continue
                if 25 * abs(depth_mm[i] - depth_mm[j]) < depth_mm[max(i, j)]:
                    labels[j] = count
                    pending.append(j)
    return tuple(labels)


class TestConnectivity(unittest.TestCase):
    def test_invalid(self):
        self.assertEqual(connected_regions([0, 4501, 32767, 65535], 4, 1), (0, 0, 0, 0))

    def test_strict_threshold(self):
        self.assertEqual(connected_regions([960, 1000], 2, 1), (1, 2))
        self.assertEqual(connected_regions([961, 1000], 2, 1), (1, 1))

    def test_no_row_wrap(self):
        self.assertEqual(connected_regions([0, 1000, 1000, 0], 2, 2), (0, 1, 2, 0))

    def test_transitive(self):
        self.assertEqual(connected_regions([1000, 1030, 1060], 3, 1), (1, 1, 1))

    def test_more_than_six(self):
        self.assertEqual(connected_regions([1000, 0] * 8, 16, 1),
                         tuple(v for i in range(1, 9) for v in (i, 0)))

    def test_full_grid(self):
        self.assertEqual(connected_regions([1500] * (128 * 106), 128, 106), (1,) * (128 * 106))

    def test_invalid_contract(self):
        with self.assertRaises(ValueError):
            connected_regions([1000], 2, 1)
        with self.assertRaises(ValueError):
            connected_regions([-1], 1, 1)


if __name__ == "__main__":
    unittest.main()
