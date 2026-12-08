# Phase 5 — Renderer maturity

## Status

Planning. Phase 5 prioritizes the renderer before physics and audio integration.
The Phase 4 static-mesh foundation is usable, but its remaining verification
gaps are carried into the first Phase 5 milestone.

## Goal

Grow the Phase 4 DiligentCore renderer into a reliable, measurable renderer
that supports a useful material model, efficient repeated geometry, lighting,
shadows, and the multi-pass scheduling those features require. Keep D3D12 and
Vulkan on one engine-level rendering path, preserve the headless core boundary,
and keep all device/context work on the renderer owner thread.

"Mature" here means the renderer has stable resource/material/frame contracts,
validated backend behavior, and measured performance for the first supported
scene workload. It does not mean porting every legacy feature or building a
general-purpose rendering framework before Wednesday needs it.

## Phase 4 carry-over gaps

Phase 4 achieved its first visible vertical slice: the imported static glTF
fixture renders through D3D12 and Vulkan in local three-frame smokes, and
headless scene-preparation tests pass. The following items remain unverified
or incomplete and must be addressed before treating the foundation as fully
closed:

- Add a separately labelled GPU integration path for backend/device and
  swap-chain startup, a bounded imported-scene draw, resize, and clean
  shutdown. Keep it out of ordinary hardware-independent CTest runs unless a
  compatible display and backend are explicitly available; report skips with
  a clear reason.
- Exercise resize behavior rather than relying only on code inspection. The
  test must verify that rendering resumes at the new framebuffer size without
  stale-size resources or a crash.
- Run and record a Release build of the new static-mesh renderer path, in
  addition to the already verified Debug build and headless tests.
- A successful frame count alone does not prove that visible geometry was
  drawn. Add a low-cost content check when practical (for example, controlled
  readback or a deterministic capture assertion); do not make fragile
  screenshot matching a prerequisite for the first integration harness.

The D3D12 and Vulkan local smoke results are useful evidence, but do not replace
repeatable GPU integration coverage. Textures, a full material model,
instancing/batching, lighting, shadows, and a render graph were explicitly
deferred by Phase 4 and are Phase 5 work, not Phase 4 defects.

## Architecture and invariants

### Public boundary and frame data

- Keep DiligentCore and GLFW types private to `wednesday_renderer`. Public
  renderer, material, and frame-submission types remain engine-owned.
- Keep `wednesday_core`, asset parsing, and ordinary unit tests buildable
  without a graphics SDK, window, or GPU.
- Define a compact immutable render-frame description from scene state:
  views/cameras, renderable mesh instances, material references, bounds, and
  lights as each feature is introduced. Renderer extraction must not retain
  mutable scene-node pointers across frames.
- Replace the one-shot smoke API only as the lifecycle and resource needs
  become concrete. Avoid exposing device/context pointers or committing to a
  large public rendering API before materials and resource ownership are
  specified.

### Threading, ownership, and lifetime

- GLFW/window, Diligent device/context, swap chain, GPU resource creation and
  destruction, command submission, and presentation remain on one renderer
  owner thread.
- Worker-pool jobs may parse/decode assets or prepare immutable CPU frame
  data from owned snapshots. They must not call Diligent or capture mutable
  scene nodes.
- Publish GPU resources on the renderer thread after successful CPU
  preparation. Define explicit ownership and release ordering for textures,
  meshes, materials, pipelines, and their device before adding caching or
  hot-reload behavior.
- Do not add deferred contexts or concurrent GPU submission without measured
  need and a separate synchronization/resource-lifetime design.

### Materials and asset boundary

- Keep imported material descriptions backend-independent. Start with the
  glTF metallic-roughness workflow already represented by Phase 3 CPU assets:
  base-color factor/texture, metallic and roughness factors/texture, and
  explicitly supported alpha behavior.
- Define a deliberate supported subset, color-space rules, sampler defaults,
  texture upload/mipmap policy, and missing-texture/error behavior. Report
  unsupported glTF features instead of silently substituting success-shaped
  defaults.
- Keep texture decode and CPU staging outside the renderer; upload and GPU
  object lifetime remain renderer-owned. Avoid PBR shader/material
  permutations until the actual supported material properties are settled.
- Defer material graphs, arbitrary user shaders, animation/skinning, and
  streaming unless the initial renderer workload requires them.

## Work sequence

### 0. Close Phase 4 verification gaps

Implement a labelled graphics integration mode and deterministic resize
exercise; add clear capability/skip reporting; run Debug and Release builds
with the optional renderer. Determine a minimal way to establish that the
fixture produced visible content without making screenshot comparison brittle.

**Exit gate:** repeatable D3D12 and Vulkan integration runs where available,
or an explicit recorded skip reason; headless CTest remains GPU-independent.

### 1. Stabilize frame submission and GPU resource ownership

Specify the renderer lifecycle and immutable frame data contract. Add the
minimum resource handles/cache needed to share uploaded meshes, textures, and
materials safely across frames. Keep GPU object creation, replacement, and
release on the owner thread; add CPU tests for frame extraction and resource
description validation.

**Exit gate:** multiple renderables can be submitted from an immutable frame
snapshot; resize and shutdown release or retain resources according to a
documented lifetime rule.

### 2. Implement the initial material system

Upload and sample base-color textures and support base-color factors. Add the
metallic-roughness inputs needed for a basic physically based material, then
support alpha modes deliberately rather than enabling blending globally.
Document unsupported inputs and color-space conversion.

**Exit gate:** at least one real textured glTF fixture renders with expected
material distinctions on both backends; importer/material diagnostics remain
visible and CPU tests cover invalid references and unsupported features.

### 3. Add batching and instanced rendering

Group compatible opaque work by pipeline/material/mesh and instance repeated
meshes where it reduces submissions. Keep transparent ordering separate.
Benchmark representative scenes and record CPU submission time, draw count,
instance count, and upload volume. Add static batching only if measurements
show it is useful; do not assume one batching technique is optimal for every
asset.

**Exit gate:** repeated instances of the same mesh/material use fewer draw
submissions than per-object rendering, with identical scene output and
measured benchmark results.

### 4. Add lighting and shadows

Introduce a small, well-defined light model and a basic shadow path. Start
with a minimal light type and shadow map that exercise the needed render
passes; expand to point/spot lights only with explicit limits and validation.
Use the previous engine's Forward+ and shadow implementation as reference,
not as a mandate to copy its resource caps or architecture.

Add Forward+ tiled light culling after scenes and benchmarks demonstrate that
the simpler light path is a bottleneck. Select tile size, limits, and fallback
behavior from measurements and documented GPU constraints.

**Exit gate:** lights and shadows work in the supported material path on both
backends, with bounded-resource diagnostics and a benchmark showing behavior
as light counts increase.

### 5. Introduce a render graph when multiple passes need it

Once the main color/depth and shadow passes exist, evaluate a small render
graph/pass scheduler for explicit dependencies, resource transitions,
transient lifetimes, and resize. Prefer the smallest design that solves those
observed needs. Do not make a generic graph a prerequisite for materials or
basic instancing.

**Exit gate:** pass ordering and resource lifetime are explicit and tested;
adding a pass does not require hidden global ordering or backend-specific
logic in scene traversal.

## Testing and CLI

- Keep default `wednesday test` and CTest headless and deterministic.
- Extend CPU tests for frame extraction, culling inputs, material validation,
  batch formation, instance data, and light-list preparation.
- Keep GPU tests separately labelled and capability-gated. Test device and
  swap-chain creation, bounded frames, imported fixtures, resize, and clean
  shutdown; surface logs and clear skip reasons.
- Provide CLI workflows to render a named fixture/asset with an explicit
  backend and bounded frame count, and to run repeatable rendering benchmarks.
  CLI failures must return non-zero and identify import, device, pipeline,
  resource, or presentation failures.
- Verify Debug and Release headless builds/tests. Verify the optional
  renderer in both configurations where practical. Run D3D12 on Windows and
  Vulkan wherever a compatible loader, device, and display are available.
- Record baseline benchmark methodology and hardware. Do not impose numeric
  performance promises before collecting comparable measurements.

## Sequencing with other systems

Physics and audio are intentionally deferred until the renderer's asset,
material, resource-lifetime, and frame-submission boundaries are stable.
Neither subsystem should depend on Diligent types; their eventual integration
should use engine-owned scene/component interfaces. Do not block independent
headless core improvements on renderer work.

## Explicitly deferred

- Editor viewports, ImGui integration, in-game UI, post-processing, and
  arbitrary user shader/material graphs.
- Render-thread split, deferred contexts, multi-queue scheduling, or worker
  threads making graphics API calls.
- GPU residency/eviction policy, hot reload, and streaming beyond the minimal
  resource lifetime needed by the supported scenes.
- A feature-for-feature port of the legacy `RenderingManager`; use its
  Diligent setup, Forward+, shadow, and profiling paths as evidence and
  reference only.
