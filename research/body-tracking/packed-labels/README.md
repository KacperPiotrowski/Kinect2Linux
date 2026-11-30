# Packed depth and label input: static research note

Date: 2026-11-29. Related to #39, #49 and #50.

## Scope and provenance

Re-examined the locally supplied vvtechs.dll (PE x64; SHA-256
`76206b59c1c6d77c3f123c6ddeb1560ee7976fb3d2fa32a9cb1bd1f780d1f912`)
using static disassembly and inspection of read-only constants. No DLL execution,
proprietary source or shader extraction for redistribution, or live sensor test.
Addresses below identify observations in that exact binary; they are not portable
API addresses. This note contains behavioral observations, not disassembly listings.

## Observed data contract

The earlier active-tile experiments accept a packed R16_UINT image, not a raw
millimeter depth frame. The producer near VA 0x1800354a0 combines a 16-bit
depth-like input and a small categorical label. For ordinary nonnegative input
values in the observed accepted range, the high field is the input multiplied by
eight, and the low three bits carry a label. Zero means no selected label.
A populated remap entry yields a value from one to six. The six-entry mapping
strongly suggests a tracked-person slot label; the exact correspondence to
public BodyIndex values or persistent tracking IDs is not established.

This is NOT three independent flags. OR-reducing the labels is suitable for
detecting whether any sampled pixel is active. It is NOT a set of body IDs:
for example, labels 1 and 2 OR to 3, even if no pixel is assigned label 3.
Do not interpret a reduced mask value as a person or anatomical part.

## Evidence

| Location (VA) | Observation |
| --- | --- |
| 0x180034c5f–0x180034cac | Maps the R16_UINT resource for writing and passes its mapped pointer to the producer. |
| 0x1800355ca–0x1800355e5 | Read-only constants include eight repeated 16-bit values of 8 and of 4501. |
| 0x1800355f0–0x180035666 | The auxiliary grid is indexed by floor(y/4), with 256 uint16 words per row; successive pairs supply a lookup index and a comparison limit shared across four source pixels. This implies a 128x106 grid with four bytes per cell for a 512x424 source. |
| 0x18003562d–0x180035681 | Signed 16-bit comparison clears inputs >=4501; positive retained values must also be strictly below the cell limit for a nonzero label contribution. The limit is converted by signed saturating packing. |
| 0x1800355a7–0x1800355c8; 0x1800356ea–0x18003574b; 0x18003579b | A six-entry runtime mapping is used to construct the label lookup. The packed staging output adds the remapped label contribution to the depth-like word multiplied by eight. The zero lookup entry is initialized to 0xffff before incrementing modulo 16 bits, resulting in no label contribution. Unmapped nonzero entries are initialized to zero before increment; do not assume they are rejected. |
| 0x180035320–0x18003545f; 0x180035985–0x180035bc5 | Related upstream state maintains six slots and updates their associations. This supports, but does not prove, the person-slot interpretation. |
| 0x1800618fc–0x1800619b1 | Reads the same resource, samples even coordinates and takes only the low three bits. The observed binary uses a fixed 2048-byte step between sampled rows; configurable row pitch in #49 is our reference extension, not a verified feature of the binary. |

For valid nonnegative input, the field arithmetic alone permits the following
illustrations (synthetic, not recorded sensor outputs):

| Depth-like value | Final label | Packed word |
| ---: | ---: | ---: |
| 1000 | 0 | 8000 |
| 1000 | 1 | 8001 |
| 1000 | 6 | 8006 |
| 4500 | 6 | 36006 |

The observed producer's range and cell gate can suppress a label even when a
coarse cell contains a candidate. Inputs with the signed high bit set are
outside the normal nonnegative domain; the SIMD comparisons are signed and
the 16-bit multiply/add wraps, so do not extend this table to arbitrary
uint16 inputs or claim equivalence for invalid depth sentinels.

## What this means for Kinect2Linux

- The existing CPU and Vulkan parity checks demonstrate correctness of tile
  reduction for synthetic packed input, not successful depth-to-person
  segmentation.
- Raw depth must never be passed directly into the low-three-bit extractor
  as if those bits identified a person. A separate, validated producer is needed.
- The 128x106 auxiliary grid appears to contain a candidate label/index and
  depth limit. Its upstream production and the runtime remapping still need
  validation; six slots alone do not prove the full BodyIndex contract.
- Preserve separate depth and categorical labels in our own public API until
  the algorithm has been validated; packing is an internal research format.

## Next correctness milestone

Trace the auxiliary grid and six-slot mapping upstream from
0x180034f90 / 0x1800358e0, including the call to 0x18005d590, and determine
how candidate regions and limits are produced from sensor data. Check both
normal and optional provider paths. Then design independent synthetic fixtures
for valid/invalid depth and label gating, and a depth-based segmentation
reference with measured behavior on real frames.

No optimizer, benchmark, new GPU kernel, production integration or full
tracking implementation is included in this note. No claim of SDK equivalence,
25-joint tracking, public BodyIndex compatibility or real Kinect validation.
