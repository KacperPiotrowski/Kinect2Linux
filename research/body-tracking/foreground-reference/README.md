# M2: controlled-scene foreground and seeded region reference

Related to #39, #52 and #53. Independent experiment; not a reproduction
of the Microsoft tracker and not a production person detector.

## Contract

Input: two aligned depth images in millimeters, from the same stationary
camera and unchanged background, one taken before the subject enters.
Both must use the same dimensions and distortion convention. No calibration
is fabricated. The experimental 450–4500 mm range follows the existing
point-cloud tool, not the complete hardware range.

For each pair of valid samples, if baseline - current > margin_mm,
the pixel is foreground. Differences within the margin are background.
Invalid samples and changes farther from the camera are unknown.
The caller supplies the margin; 50 mm in tests is a synthetic fixture
parameter, not a calibrated or recommended Kinect threshold.

A caller-supplied foreground seed selects a four-connected component.
The result preserves the original pixel indices; unknown pixels are
not traversed. Keep the state plane alongside the Boolean mask so that
unselected/unknown pixels are not interpreted as verified background.
The seed is not a human detection. Stationary subjects remain detectable
against a fixed empty-scene baseline.

## Correctness checks

Run from the repository root:

    python3 -m unittest discover -s research/body-tracking/foreground-reference -v

11 synthetic tests passed locally with Python 3.13.5. The suite includes
empty scene, strict margin, invalid depth, stationary subject, isolated
distractor, row/diagonal boundaries, unknown pixels, invalid seed,
touching objects, full native grid indexing and invalid input contracts.
A separate dependency-free GitHub Actions workflow runs the suite.

## Limitations and next step

Moved furniture can become foreground. A person touching another
foreground object can merge with it; the corresponding test intentionally
demonstrates this failure mode, not successful separation. Occlusions,
invalid depth gaps, changing backgrounds and camera movement can cause
misses. The baseline must not contain the subject. There is no automatic
seed selection, human classification, temporal tracking or live capture.

This is a useful reference for controlled recordings, not a requirement
that the eventual SDK always capture an empty background. Next: test
with labeled real depth pairs, report foreground/person IoU, missed
foreground and false positives separately, then investigate geometry and
depth discontinuities for separating touching objects and selecting a
human candidate. No accuracy claims until validated on real data.

M1 (calibration transport and real hardware verification) remains open.
No production SDK integration, AI, proprietary model data or optimization.
