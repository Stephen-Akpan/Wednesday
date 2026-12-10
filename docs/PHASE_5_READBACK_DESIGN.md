# Phase 5 deterministic render readback

## Public API and dependencies

Add opt-in final-frame capture to the existing renderer options and result.
The result owns tightly specified RGBA8 pixels and dimensions; the Diligent
types needed for staging textures and mapping remain private to
`wednesday_renderer`. A `wednesday render --readback` option exposes compact
image statistics for CLI smoke tests without writing files.

## Ownership and lifetime

The renderer owner thread creates a CPU-readable staging texture, copies the
rendered swap-chain image into it, waits for completion through the immediate
context, maps it, and copies pixels into the result before releasing the
staging resource. The capture is requested only for a bounded final frame;
regular rendering and benchmark paths do no readback work.

## Scene, material, and lighting validation

Use deterministic GPU integration coverage with an engine-owned synthetic
scene with simple known geometry/materials. Readback assertions check that
the expected surfaces produce visible pixels, base-color channels are
distinguishable, metallic/roughness inputs affect the result, and enabling a
shadow changes pixels in the expected region. Assertions use broad channel
ranges or relative comparisons rather than exact screenshots.

## Serialization and verification

There are no project or scene serialization changes. Keep GPU coverage
opt-in, capability-gated, and labelled by backend. Verify D3D12 and Vulkan
where available, plus the default renderer-disabled build and CTest suite.

The renderer now captures RGBA8 sRGB output through a staging texture on the
owner thread, with explicit queue synchronization and format normalization.
`wednesday render --readback` reports non-background pixel coverage. Synthetic
GPU CTests assert base-color texture, metallic/roughness response, direct
illumination, and shadowed receiver pixels on both D3D12 and Vulkan. Debug and
Release renderer suites pass 27/27; the renderer-disabled Debug suite passes
13/13. Exact pixel expectations for the katana remain future work.
