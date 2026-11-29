# Two region-labeling passes and slot association

Static follow-up, 2026-11-29. Binary SHA-256 verified:
76206b59c1c6d77c3f123c6ddeb1560ee7976fb3d2fa32a9cb1bd1f780d1f912.
No execution or redistribution of proprietary code.

## Observations

- 0x180057c80 calls the region-labeling routine with mode 0, and
  0x180057cb8 groups records by label.
- 0x180057ce0–0x180057d1f copies the 16-bit region IDs into a separate
  plane (+0xdad70) and clears the original label fields. It processes
  3392 groups of four records = 13568 cells.
- 0x180057db5 invokes the same labeling routine with mode 1, using the
  same connectivity plane but separate statistic buffers. The mode
  switch at 0x180054096–0x1800540dd selects connectivity masks 1/2
  versus 4/8; mode 1 additionally tests record flag 0x02 at
  0x18005412c–0x180054135. The flag semantics are not yet established.
- 0x180057e45 groups the second set of records; 0x180058330–0x180058364
  uses the saved first-pass IDs to populate entries in a mapping table
  for second-pass IDs whose entries are 0xffff, excluding labels
  0 and 2399. This is evidence of association between the two passes,
  not proof of a one-to-one mapping of all regions.
- 0x1800583f8–0x180058479 visits six slot records, conditionally
  updates a vector and a depth-dependent statistic, and blends with
  an existing statistic in one branch. 0x1800584e0 distinguishes
  labels 1–6 from labels above 6. The latter face an extra geometric
  comparison at 0x1800584e5–0x18005852c. Its plane semantics and
  downstream selection criteria remain open.

## Independent experiment

The companion test_region_reference.py implements a generic graph flood fill
for coarse depth grids. It explicitly uses millimeters, valid inputs 1–4500,
four-connected neighbors and a strict relative 4% edge predicate. The later
row-major endpoint supplies the reference; exact integer arithmetic is a
deliberate test-model choice. IDs begin at 1, with 0 invalid. This is not a
translation or reconstruction of the proprietary two-pass algorithm. It
does not implement either original flag plane, reserved slots, person detection,
tracking, coarse-depth generation, or skeletal classification.

Run from repository root:

    python3 -m unittest discover -s research/body-tracking/packed-labels -p 'test_region_reference.py' -v

Seven synthetic tests passed locally before publication. The experiment
is not wired into the repository CI yet. It can merge distinct objects
at similar depths, and a chain of individually continuous edges can span
a depth difference greater than 4%. Region IDs must not be interpreted as
person IDs. Do not use this model as a production tracker.

Next: establish the two connectivity predicates and the meaning of
the geometric filters, trace actual depth-plane generation, and design
a person-candidate acceptance test with labeled frames.
No performance optimization is in scope.
