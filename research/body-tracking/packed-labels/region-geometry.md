# Region geometry and association: functional observations

2026-11-30. Follow-up to [functional goals](functional-goals.md).
Rechecked the original uploaded vvtechs.dll with objdump; SHA-256:
76206b59c1c6d77c3f123c6ddeb1560ee7976fb3d2fa32a9cb1bd1f780d1f912.
Static analysis only. Addresses are VAs for this binary.

## Evidence and interpretation

- 0x1800584e0–0x18005852c: region IDs above six receive an additional
  affine geometric test, consisting of the dot product of three
  vector components plus a fourth component of the coefficient vector.
  The comparison constant at 0x1801a5950 is float32 50. This resembles
  a plane-side test, but coefficient origin, normalization, axis
  convention and units are unverified. It is not proof of floor detection.
- 0x18005842b–0x180058467 and 0x1800585b4–0x1800585d4:
  an integer statistic is multiplied by the square of a scaled third
  vector component. In one branch the result is blended with an
  existing statistic. A perspective-dependent area-like quantity is a
  plausible interpretation, not an established physical measurement.
- 0x180058850–0x1800589d3: loops over nonempty temporary regions
  starting at ID 7 and tests existing slot records. Observed conditions
  include a component comparison, a per-region/per-slot uint16
  comparison with 100, a scaled cross-product-like squared norm,
  and an alternative squared vector-distance score. The code retains
  a lower score, checks a final threshold, and conditionally calls
  0x180053810 with region and selected slot indices. The scaling vector
  at 0x1801abbb0 is (1, 1, 0.75, 1). These are signs of geometric
  association; the exact physical interpretation of the scores and
  support statistic is not established.
- 0x180058a30–0x180058e6e: another temporary-region loop examines
  slot states and several geometric/statistical comparisons, followed
  by a conditional call to 0x180053a80 with region and slot indices.
  The full conditions and callee side effects are not yet traced.

The evidence supports the goal of rejecting implausible regions and
associating remaining regions with existing tracking state. It does
not establish how a new human is first recognized. Do not equate
association to an existing slot with human detection.

## Independent CPU experiment

The companion test_region_geometry.py computes sample count, centroid,
axis-aligned minimum/maximum and extent of each temporary region from
already calibrated camera-space points in meters. It ignores label 0
and rejects missing/nonfinite or nonpositive-Z samples assigned to a
positive region ID. It does not derive calibration or assume gravity
is aligned with camera Y. The descriptors concern observed samples,
not the complete object. No fixed human-size acceptance thresholds,
floor estimate, association rule or classifier are introduced.

Eight tests passed locally using Python unittest on synthetic points,
including empty scenes, independent labels, translation invariance,
wall-like versus narrow region extents, descriptor ambiguity,
partial visibility and invalid inputs. The Git blob of the committed
test file matches the tested local file:
afb0ec49d99ecb8efd85b29bfdb1cd6e3cc810dd.
This is not real-world person-detection validation and is not a
reconstruction of proprietary code.

Run:

    python3 -m unittest discover -s research/body-tracking/packed-labels -p 'test_region_geometry.py' -v

Next: independently verify depth-to-camera-space geometry using known
calibration, trace the two association callees and coefficient source,
and design a candidate-association reference with explicit uncertainty
and labeled positive/negative sequences. In particular, a chair,
a partially visible person and a person touching furniture must not
be silently classified by a single bounding-box rule.

No AI training, new dependencies, optimization or production ABI.
No proprietary binary, shader, code listing or model data committed.
