# Body tracking: functional goals and module boundaries

2026-11-30 — research follow-up to #39 and the packed-label experiments.

## Public evidence and local static observations

Microsoft Research describes estimating joint positions from depth images via
per-pixel body-part classification and decision forests. See:
- https://www.microsoft.com/en-us/research/publication/efficient-human-pose-estimation-from-single-depth-images/
- https://www.microsoft.com/en-us/research/video/body-part-recognition-and-the-development-of-kinect/
- https://www.microsoft.com/en-us/research/blog/kinect-body-tracking-reaps-renown/
- https://learn.microsoft.com/en-us/previous-versions/windows/kinect/dn772770(v=ieb.10)
- https://learn.microsoft.com/en-us/previous-versions/windows/kinect/dn772813(v=ieb.10)

These publications establish the problem and historical methods, not exact
equivalence between a published algorithm and the Kinect v2 shipping binary.

Reopened the supplied vvtechs.dll and verified SHA-256
76206b59c1c6d77c3f123c6ddeb1560ee7976fb3d2fa32a9cb1bd1f780d1f912.
Static inspection of DXBC RDEF reflection metadata (file offsets, not VAs):
- 0x1466f0 and 0x147240: depth, database and output bindings. The first
  includes tree count, tree size, number of levels and background threshold
  constants. This supports a tree-based classification interpretation.
- 0x147f50 and 0x14d4c0: depth, node data, reciprocal-depth lookup and
  distribution data bindings; both declare a 704-byte constant buffer
  containing a tree count and two 336-byte player-related fields.
  The first additionally declares active-work, coordinate lookup and
  writable raw body-part data buffers; the second a writable resource
  named Probability. Exact probability representation is unverified.
- Six containers starting at 0x1508f0, 0x157700, 0x15e470, 0x1651e0,
  0x17c480, 0x1831f0 declare writable raw body-part and proposal buffers,
  work lists, relative/confidence thresholds and density parameters.
  These names support a later candidate/proposal stage, not a recovered
  joint estimator or proof of dispatch order for every variant.
- Rechecked the two calls to the region labeling routine at VA
  0x180057c80 and 0x180057db5, and the intervening copy/reset of
  labels. Region extraction precedes a different anatomical task.

No proprietary code, shader bytecode, training data or model weights are
included. No DLL execution. No claim that the full classifier is recovered.

## Proposed independent functional contracts

These are engineering targets, not a reconstruction of internal Microsoft
interfaces. Keep metric units explicit; do not expose legacy packed formats
as mandatory API boundaries.

| Stage | Inputs | Output / purpose | Validation |
| --- | --- | --- | --- |
| Geometry | Depth in mm, calibration, validity | Calibrated 3D samples (m) | Known geometry, invalid samples, reprojection |
| Region extraction | Depth and validity | Temporary connected regions and statistics | Exact synthetic partitions; invalid pixels; edge cases |
| Person segmentation | Regions, geometry, optional prior state | Per-pixel person assignment, unknown/background and confidence | Foreground/person IoU, false positives, missed people, touching objects |
| Pose estimation | Person-specific 3D samples and optional previous pose | Anatomical joint hypotheses with confidence | Per-joint error in mm, missing/occluded joints, left/right errors |
| Tracking | Joint hypotheses, timestamps, previous state | Persistent identities, 25-joint pose, orientations where justified, tracking status | ID switches, jitter, recovery, bone consistency, lag |
| Publication | Validated tracking state | SDK/Studio frame with explicit units and validity | Schema and integration tests |

Region IDs are not body IDs. Active tile lists are scheduling details,
not semantic requirements. A person mask does not establish anatomical
joint locations. An uncertain or occluded joint must be explicitly marked;
do not fabricate reliable-looking coordinates.

## Scope and acceptance

Current scope: classical geometry/segmentation and independently testable
pose estimation, CPU correctness reference, Vulkan implementation when useful.
No training pipeline, custom neural network, dataset infrastructure,
new ML dependency or premature performance work. Original Microsoft
research did use machine learning; comparable anatomical accuracy without
a learned model is an open research question, not a promised result.
Keep the future option to replace the person-segmentation or pose-estimation
module without coupling it to capture, Studio or Vulkan internals.
Do not introduce speculative plugin frameworks before a second implementation
actually needs them.

Next milestone: classical person-candidate selection. Define geometric
features (3D extent, support/ground relation when calibrated, depth continuity,
temporal consistency) as independent hypotheses, not recovered Microsoft
thresholds. Test against negative examples (wall, chair, empty scene),
multiple people, partial visibility and moving background. Start with
synthetic fixtures; actual person acceptance and joint accuracy require
labeled real frames. Report misses and false positives separately.
Do not require bit-exact results from different algorithms; compare to
ground truth and explicit quality criteria. Benchmark only after correctness
is demonstrated.

This note introduces no production code or final public ABI. The final
classifier, person-selection rules, joint estimator and acceptance thresholds
remain unresolved.
