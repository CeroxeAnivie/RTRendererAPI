# Native lighting packet and receiver evidence

Publish and consume one `LightingFrameLease.Frame` as a unit. The application uses the frame's sequence, scene revision, attribute generation, clock, and submitted camera. The allocation generation protects imported resource identity; it does not identify texture contents. The same slot can publish a new sequence and fence values. Do not read a plane from one publication with an identity, camera, or validity bit from another. Call `markImported` only after successful import, enqueue the ready wait before reads and the completion signal after reads, and then return the lease.

`matchesContent` compares the scene/attribute and grid parts of the contract; callers also check their submitted sequence, clock, exact projection, rebase, and current resource ownership. `samePublication` compares the entire immutable description. Version 1/2/3 packet headers, enum ordinals, and wire format numbers are unchanged; source texture format and extent are checked before publication and independently when parsing the lease.

## Coordinates and independent signals

- The grid is top-down. `x+0.5,y+0.5` is a texel centre in edge coordinates. Divide by the actual dimensions, not a rounded scale factor. Map to NDC as `(2u−1, 1−2v)`. The supplied projection and jitter define the ray; the grid does not change them. A GL framebuffer has the opposite Y index convention, but imported D3D texel rows are not flipped by copying.
- `NORMAL_DISTANCE.xyzw` is **world shading normal** and normalized camera-ray distance, not view Z, geometric slope, or raster depth. World hit position uses the same submitted camera origin and the normalized camera-to-hit direction. Keep the geometric plane and material coverage independent. `RECEIVER_IDENTITY` is a frame-local native identity with `w=1` on hit; it is never directly comparable to a raster draw or sprite index.
- `DIRECT_GAIN.rgb` is multiplicative base light; `INDIRECT_DIFFUSE.rgb` is independent additive diffuse governed by the packet's diffuse mode. `DIRECTIONAL_SPECULAR` and dielectric radiance remain separate. A gain, edge, ray hit or diffuse sample cannot grant validity to another plane. Sparse atlases use exact integer addressing; alpha and packed channels must not be interpolated before decoding.

| Reconstruction alpha code | Measured base gain | May use in a separately proven retained packet | Prerequisite for optional direct detail |
|---|---|---|---|
| 0 (unresolved / unknown) | No | No | No |
| 64 (integrated coverage) | Yes | Yes | No |
| 128 (current only) | Yes | No | No |
| 255 (ordinary) | Yes | Yes | Yes |

This table applies only to the reconstruction-alpha plan modes. Ordinary opacity mode continues to describe material opacity. Surface ownership, support across a footprint, light visibility, material alpha/transmission, and priority for additional work are not encoded by this category and do not become interchangeable. In particular, a proven solid point keeps its current correlated-ray lighting, without proving coverage through nearby holes. Falling short of optional work leaves base light and coverage intact.

## Optional direct receiver and regional recording

`publishRasterReceivers` attaches a current GL signal and an immutable draw-row to API-instance mapping. A negative distance marks `(-T, one-based row, zero-based triangle, signed axis)` on the actual direct grid. Missing rows are zero. Publish only after queuing the producer signal, for the same non-jittered camera and complete opaque draw. The managed graphics pass resolves each row against the live native scene, validates the material, oriented triangle and hit interior, and uses the original receiver loader and lighting functions. A rejected row does not authorize a reduced search. Positive distances retain the old hint-only contract. No new output plane or global shading cache is required.

`RTR_RTXPT_REGIONAL_DIRECT=1` opts into the bounded update journal. It needs consecutive accepted packets, live private resources and complete dependency bounds. An unknown dependency or excess coverage selects the full evaluator. Separate proofs cover direct derivatives and optical/flux inputs. The regional evaluator refreshes current-only gain even when inputs otherwise match, excluding already dispatched rectangles. Each packet is encoded and fenced independently. Neither candidate is a performance claim.

## Bounded adapter diagnostics

`RTR_RTXPT_LIGHTING_BUDGET_TRACE=<csv>` is off by default. It reads the dispatch decision, sixteen-bin histogram and optional producer counts, with a bounded staging ring, and records up to 128 submitted samples plus any dropped/pending count. `raster_primary_skipped` counts actual accepted triangles before primary traversal, `primary_queried` counts fallback sites, and `rejected_owner` is the subset with rejected negative witnesses. Empty fields mean no surface producer, not zero queries.

Bin 16 is a measured interior shadow gap. Bin 15 requires a geometric break **and** opposite measured sun states on the same incident link. Bins 1–14 rank relief contrast on adjacent same-sheet samples. All three spend a single direct-site allowance after reserving `optional_sun_probe_cap`; higher priority changes order, not capacity. If a tiny grid fits a complete job but the allowance rounds to zero, only one coverage repair is permitted. Unselected cells retain their base gain and contour evidence. `coverage_admitted` counts admitted coverage jobs, not rays or milliseconds. `weighted_site_upper_bound` charges the full padded rectangle in each admitted job, not measured execution work. Never use diagnostic runs as performance samples.

CPU source cases are provided by the existing Gradle `rtxptNativeLightingCompactContractSelfTest`, and the configured native CMake targets `RtrDirectVisibilitySelfTest_check` and `RtrLightingBudgetSelfTest_check`. The latter uses the production planner and covers exact/odd grids, per-axis limits and atlas capacity. The region test exercises rejected, late and cross-generation evidence rather than treating an empty rectangle list as proof of complete reuse.
