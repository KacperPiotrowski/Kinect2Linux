# Candidate-grid producer: upstream trace

2026-11-29 — follow-up to [packed-label format](README.md), issue #39.
Static inspection of the supplied PE x64 vvtechs.dll, verified SHA-256
`76206b59c1c6d77c3f123c6ddeb1560ee7976fb3d2fa32a9cb1bd1f780d1f912`.
Used objdump and PE section/unwind metadata. No execution, hardware validation,
proprietary code listings, or model extraction. Names below are descriptive
research terms rather than recovered original symbols.

## Confirmed producer-to-consumer connection

In the normal path of 0x180034a10, the address of the outer object's
+0x9a82c buffer is passed at the call to 0x180034f90 (0x180034bec).
Tracking the Win64 stack arguments across 0x180034f90 -> 0x1800358e0
(0x1800350d2) -> 0x18005d590 (0x180035c87) -> 0x18005ce30
(0x18005e1ab) connects this buffer to the fifth argument of the last
function. In the original outer caller the same buffer is passed as the
sixth argument to the full-resolution packed-depth producer
0x1800354a0 (0x180034cac).

An optional interface at global 0x1801cf390 is called at 0x180034ffd;
a successful alternative path bypasses the normal 0x1800358e0 call.
Its runtime contract is not established here.

## Grid layout and observed rules

The final grid writer's main loop (0x18005cf20–0x18005d0aa) processes
128 columns and 106 rows. It advances the output by four bytes per cell.
The result is 13,568 cells, 54,272 bytes (512 bytes per row).
An accepted cell contains a low uint16 candidate index (1–6) and a high
uint16 depth limit; rejected cells are written as zero. The producer
forms the high field from a selected depth-like value plus 201
(0xc9), shifted 16 bits, with 16-bit truncation. This is a depth-unit
offset, not yet a calibrated distance in millimeters. In the subsequent
full-resolution packer the high field is the comparison limit and the
low field is an index into a remap, not a persistent tracking ID.

Evidence in the normal writer:

- 0x18005cee6–0x18005cf45: reads 16-byte per-cell records at tracker
  +0x9f370, plus a separate 16-bit depth-like plane at +0xd4370.
  Reads candidate and flags at offsets 12 and 14 of the record.
  A third input has 26-byte records; its complete semantics are unknown.
- 0x18005cf4c–0x18005cfa3: a conditional comparison uses record flags,
  per-slot state and a difference between two depth-like quantities.
  This branch can veto a cell. Do not treat the output as thresholding
  the current frame alone.
- 0x18005cfa6–0x18005cfcd: the main acceptance branch requires index
  1–6, a set 0x02 flag, no preceding veto and no match to a separately
  selected slot.
- 0x18005cfd3–0x18005d06d: flags enable conditional comparisons to
  left/right/up/down neighbors. The neighbors must share the candidate
  and have their own 0x02 flag. The depth-like value can increase to the
  unsigned maximum of qualifying neighbors. The flags are important:
  do not implement an unconditional 3x3 dilation.
- 0x18005d070–0x18005d0aa: adds 201, packs the high/low fields, writes
  zero on rejection and advances through the grid.
- 0x18005d0d7–0x18005d2bb: a conditional second pass considers a
  selected slot, geometric bounds and existing record flags. It may
  assign previously unaccepted cells and writes the same candidate/limit
  format. This is not modeled by the first-pass conditions alone.

## Further upstream evidence

- 0x18005d6ec–0x18005d703: exposes the 16-byte record plane and a
  separate pointer as outputs.
- 0x18005dc74: calls 0x18005c910 before later candidate construction.
  The latter conditionally updates depth-related fields in a separate
  26-byte record array using comparisons with the coarse depth plane.
- 0x18005de31 -> 0x18005a990: the depth-like input plane has 0x3500
  elements. 0x18005aa84–0x18005aac2 accepts unsigned values 1–4500
  (comparison of value minus one with 4499 in 16 bits), maps others
  to 0x7fff, and stores them at tracker +0xd4370. A copy of the previous
  plane is taken before overwriting it.
- 0x18005e082 -> 0x180057b60: the latter calls 0x180057710
  (0x180057be3), 0x180054000 (0x180057c80 and 0x180057db5) and
  0x1800579b0 (0x180057cb8), supplying the 16-byte record plane
  and multiple auxiliary buffers. The initial candidate-generation
  rules, classifier input and relationship between these passes
  remain to be established.
- 0x18005e1ab calls the final grid writer after the above processing.

## Engineering consequence

There are two different 128x106 representations: this 32-bit per-cell
candidate/limit grid and the downstream 8-bit OR-reduced mask in #49.
They must not be conflated. The full-resolution R16_UINT producer sits
between them. Candidate labels are categorical; OR-reduced values
indicate activity, not a set of person IDs.

The independent implementation should have explicit validity, candidate
assignment and depth fields with tests for invalid depth, neighboring
people, empty frames and temporal state. We should not simply assign a
body label to every pixel below a fixed depth threshold. Such a heuristic
would be foreground detection, not validated person segmentation.

Next: inspect 0x180057710 / 0x180054000 / 0x1800579b0 and trace the
coarse depth input to its producer before selecting an independent
segmentation method. Then implement a CPU correctness reference and
evaluate labeled synthetic and real depth frames. No optimization until
the semantic contract and correctness are established.

No production code changes; this note is not a full reproduction of the
original algorithm or proof of equivalence to the Microsoft SDK. The
optional provider path, precise flag meanings, geometric predicates,
depth units, public BodyIndex mapping and tracking/classification
accuracy remain open.
