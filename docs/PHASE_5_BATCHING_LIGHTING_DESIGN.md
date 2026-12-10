# Phase 5 batching and multi-light validation

## Public API and boundaries

Represent directional lights as a bounded engine-owned list with at most four
entries. Keep one optional shadow-light index because the current renderer
owns one directional shadow map. Validate every direction/color/intensity and
reject an out-of-range shadow index. Point/spot lights and Forward+ remain out
of scope until measured workloads justify them.

Extend renderer benchmark results with per-frame GPU duration-query time for
the shadow and main passes. Query creation, recording, and result collection
remain inside `wednesday_renderer`; CPU submission metrics remain separate.
The CLI accepts `--directional-lights 1..4` and prints the configured light
count with CPU and GPU benchmark timings. Duration-query use is bounded to 128
measured frames per run.

## Ownership and lifetime

Prepared light data is immutable per frame. GPU lighting constants and
duration queries are created/updated/read on the renderer owner thread.
Measured-frame queries are bounded by the requested benchmark frame count,
then consumed after the immediate context is idle. No worker-pool jobs or
serialization paths access GPU objects.

Batch equivalence tests use a deterministic grid of identical opaque
primitives. One version shares a material and becomes one compatible batch;
the reference uses distinct but identical materials and retains one draw per
primitive. Compare final RGBA readbacks and benchmark submission/GPU metrics.

## Serialization and verification

No scene/project serialization changes are required. Add CPU validation tests
for the light-count limit and shadow index. Add opt-in D3D12/Vulkan GPU tests
for exact batched/unbatched pixel equality and light response at 1, 2, and 4
directional lights. Report measurements without imposing hardware-independent
timing thresholds.

## Local validation snapshot

The Debug validation run used an Intel UHD Graphics 620 and four measured
frames after two warm-ups. For the 64-primitive workload, CPU submission
averages (unbatched -> batched) were 2539 -> 829.75 us on D3D12 and 2464.25 ->
729.5 us on Vulkan. GPU shadow/main-pass averages were 508.75 -> 547.25 us on
D3D12 and 810 -> 371.25 us on Vulkan. The GPU timings vary between runs and
backends; they are observations, not pass/fail thresholds.

On the batched workload, GPU time for 1/2/4 directional lights was 547.25 /
586.5 / 880.5 us on D3D12 and 371.25 / 520.5 / 788 us on Vulkan. Pixel
readback differed at 121104 pixels between the one-light and four-light
images. The measurements exercise the current workload and do not establish a
general renderer performance baseline.
