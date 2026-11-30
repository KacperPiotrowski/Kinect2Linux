# Early connected-region construction

2026-11-29. Follow-up to [candidate grid](candidate-grid.md) and [packed labels](README.md).
Static inspection of locally supplied vvtechs.dll, SHA-256
`76206b59c1c6d77c3f123c6ddeb1560ee7976fb3d2fa32a9cb1bd1f780d1f912` (verified again).
No execution or proprietary code/model redistribution. The observations below
are not a complete segmentation algorithm or an SDK compatibility claim.

## Relative depth continuity, before candidate assignment

At 0x180057be3, the caller supplies the 16-byte record plane at
tracker +0x9f370 and a 4-byte-per-cell output plane at +0x1b96a0
to 0x180057710.

- At 0x18005774d and 0x18005792e the function loads the same
  constant at 0x1801ab980: four float32 values, each approximately
  0.04 (encoding 0x3d23d70a).
- At 0x1800577e3–0x180057806 the third float lane of successive
  records is compared using absolute difference against 0.04 times
  the current record's third float lane. The fourth lane is also
  interpreted as flag bits, not simply as a geometric coordinate.
- At 0x180057850–0x180057951 a second comparison uses a record
  0x800 bytes earlier (128 records), consistent with an upper
  neighbor on a 128-column grid. Another uses the preceding record.
  Both comparisons use the same relative threshold and additional
  record flag tests. Do not assume an unrestricted adjacency graph:
  exact validity/edge conditions and row-boundary behavior remain
  to be verified.
- The first output entry is initialized to zero, followed by 127
  entries, then 0x3480 (13440) entries, totaling 13568.
- Output is an integer bit field; the normal pass described below
  consumes bits 1 and 2 for preceding-row and preceding-record
  connectivity respectively. Other bits and source record flags
  require further interpretation.

For a positive finite current depth D, the observed comparison is
consistent with abs(D - neighbor_depth) < 0.04 * D.
For illustration, if depth is expressed in meters, at 1 m the
threshold is 4 cm and at 2 m it is 8 cm. This is a relative
continuity test, distinct from the later integer depth gate. The
examples are conditional on units; no calibration claim.

## Temporary region IDs, not just six body slots

At 0x180057c80 the normal caller invokes 0x180054000 with mode zero,
using the connectivity plane and 16-byte record plane above.

- 0x1800540e1–0x180054101 initializes two uint16 tables with IDs 0–6.
- 0x180054120–0x1800541ed scans 0x3500 records, using the flag field
  at record offset 14. With mode zero the preceding-row and
  preceding-record masks are 1 and 2 respectively. The associated
  temporary IDs are stored at record offset 12.
- If neither eligible neighbor supplies a label, the function can
  allocate a new temporary label, starting at 7. If both supply
  different labels, the tables are updated to merge equivalence
  classes. This strongly supports a connected-component labeling
  interpretation, with extra validity and reserved-label handling.
- 0x180054230–0x1800542bb compacts/renumbers equivalence classes;
  a count reaching 0x960 (2400) branches away from the normal path.
  0x95f (2399) appears as a special label in the subsequent pass.
  This is evidence of a bounded internal region-label space, not
  2400 people, and not evidence that every ID below that limit is usable.
- 0x180054330–0x18005443c remaps labels, accumulates counts,
  per-lane minimum/maximum values, conditional sums and flag-related
  statistics. The physical meaning of every statistic remains open.

At 0x180057cb8, 0x1800579b0 builds prefix offsets from per-label
counts and groups pointers to all 13568 records by their label.
This makes later per-region processing plausible. It is not in
itself a classifier of human anatomy.

The downstream six-slot candidate writer must be distinguished from
these earlier temporary labels: the early stage demonstrably uses
values beyond six. This also gives a concrete reason that a uint16
label type is useful upstream, although the reason for retaining
16 bits in the final two-field packed cell is not established.

## Clarification of the 201 depth gate

0x18005d070 adds 201 before packing the upper 16-bit field.
0x180035666 compares the packed limit with the retained pixel depth
using a strict signed 16-bit greater-than comparison (limit > depth).
For ordinary positive integers without overflow or saturation:

  depth < reference + 201  iff  depth <= reference + 200

Thus 201 is the stored offset, while 200 is the maximum accepted
positive difference for that comparison alone. A 20 cm interpretation
requires confirmation that the inputs are in millimeters. The use
of a strict SIMD comparison is directly observed; the authors'
performance motivation is not known.

## Next correctness milestone

Inspect the processing after region labeling/grouping in 0x180057b60
to determine how the temporary components are associated with
reserved slots 1–6. Trace the producer of the record plane and its
validity flags. In parallel, design an independent graph-connectivity
CPU reference with explicit depth units, invalid-sample rules and
row-boundary tests; do not equate a connected region with a person.
No optimization, production integration, or tracking accuracy claims.
