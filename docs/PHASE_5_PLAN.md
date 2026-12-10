# Phase 5 — Renderer maturity

## Status

Implementation underway. The Phase 5 renderer and sandbox build in MSVC Debug
and Release. Bounded GPU integrations cover the bird and katana assets and the
combined renderer showcase on D3D12/Vulkan, including pixel-level material,
lighting, and double-sided checks. A Release benchmark matrix covers both
fixtures, backends, and 1/2/4 directional lights. The render-graph question has
been evaluated and deferred; see the
[final gates note](PHASE_5_SHOWCASE_AND_FINAL_GATES_DESIGN.md).
Manual interactive controls remain unverified.

The renderer sandbox's controls now use the engine-owned `InputBus`: GLFW
callbacks enqueue typed input events, and the renderer consumes held-key state
after dispatching on the owner thread. The bus also supports key/button edge
queries, mouse motion/scroll state, focus-loss release, and ordered event
subscriptions; it has no serialization impact.

## Goal

Grow the Phase 4 DiligentCore renderer into a reliable, measurable renderer
that supports a useful material model, efficient repeated geometry, and
lighting/shadows. Evaluate multi-pass scheduling only when the pass/resource
complexity justifies it. Keep D3D12 and Vulkan on one engine-level rendering
path, preserve the headless core boundary, and keep all device/context work on
the renderer owner thread.

"Mature" here means the renderer has stable resource/material/frame contracts,
validated backend behavior, and measured performance for the first supported
scene workload. It does not mean porting every legacy feature or building a
general-purpose rendering framework before Wednesday needs it.

## Phase 4 carry-over gaps

Phase 4 achieved its first visible vertical slice: the imported static glTF
fixture renders through D3D12 and Vulkan, and headless scene-preparation tests
pass. The first Phase 5 implementation now registers opt-in, labelled GPU
integration tests for backend/device and swap-chain startup, bounded
imported-scene drawing, resize, and shutdown. Tests remain outside the default
headless CTest suite, and report environment unavailability as a CTest skip.

The Debug and Release optional-renderer builds and bounded D3D12/Vulkan
integration tests are now verified locally. Scene runs require and report
indexed-draw submission. Optional final-frame readback and controlled content
assertions now verify known material, direct-light, and shadow responses
without relying on fragile screenshot matching.

The earlier D3D12 and Vulkan smoke results are now supplemented by repeatable
GPU integration coverage. Textures, material factors, instancing/batching,
and the first directional-light/shadow slice are implemented incrementally in
Phase 5. A render graph and broader lighting features remain future work, not
Phase 4 defects.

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

The labelled integration mode, deterministic resize exercise, and
environment-unavailable skip reporting are implemented. Optional-renderer
Debug and Release builds completed. All 18 bounded graphics tests pass in both
configurations, covering bird and katana render/benchmark, sandbox, combined
showcase, CLI readback, light-count benchmarks, and imported-asset pixel
validation for D3D12 and Vulkan.

**Exit gate:** repeatable D3D12 and Vulkan integration runs where available,
or an explicit recorded skip reason; optional-renderer Debug and Release builds
verified; headless CTest remains GPU-independent. Pixel-level checks cover
deterministic synthetic materials, imported bird/katana texture response, and
lighting. Exact screenshot matching of the katana appearance remains out of
scope; the checks assert bounded pixel changes rather than a golden image.

### 1. Stabilize frame submission and GPU resource ownership

Add an optional interactive renderer sandbox client that imports a static
scene through the worker-pool asset pipeline, presents it continuously, and
supports orbit/zoom, resize, and clean close. Keep a bounded frame limit for
automated GPU tests. Use the client to exercise the renderer lifecycle and
immutable frame/resource contracts in real time. Validate prepared scene
payloads before GPU buffer creation. Keep GPU object creation, replacement,
and release on the owner thread, using per-run resource lifetimes. Defer
shared handles/caching until multiple independent frames actually reuse
meshes or materials; retain CPU tests for malformed frame data. The initial
implementation validates indices, triangle topology, buffer-size limits,
positions, and colors before upload. GPU resources stay scoped to the
renderer run, are flushed before destruction, and are recreated only where
resize changes aspect-dependent vertex data.

**Exit gate:** multiple renderables can be submitted from an immutable frame
snapshot; resize and shutdown release or retain resources according to a
documented lifetime rule.

**Current status:** the sandbox client, interactive view controls, resize
handling, and bounded GPU tests are implemented. CPU view tests pass, and
optional-renderer Debug/Release builds plus bounded D3D12/Vulkan integration
tests pass. An `EngineContext`-owned input bus now drives those controls;
its six focused tests pass in Debug and Release. Manual interactive control
checks remain outstanding.

### 2. Implement the initial material system

Upload and sample base-color textures and support base-color factors. Add the
metallic-roughness inputs needed for a basic physically based material, then
support alpha modes deliberately rather than enabling blending globally.
Document unsupported inputs and color-space conversion.

**Current status:** base-color factors and sRGB textures plus linear
metallic-roughness textures are uploaded and sampled; glTF filtering and
address modes are retained; opaque and alpha-mask rendering are implemented.
The Cook-Torrance/GGX path multiplies metallic by the texture blue channel and
roughness by green. The katana fixture has seven primitives sharing these
material inputs and is included in bounded render/benchmark integrations on
both backends. Normal/occlusion/emissive textures and alpha blending remain
unsupported and are reported. Synthetic pixel tests verify base-color texture,
metallic/roughness-map response, and directional-light response on both
backends. Imported-asset readbacks show the expected texture/light pixel
changes without requiring brittle golden images. The fixture's unit normals
are predominantly aligned with triangle winding; double-sided materials now
flip interpolated normals for back-facing fragments. Its normal map remains
unsupported and reported.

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

**Current status:** repeated references to the same imported primitive are
combined into one indexed instanced draw with per-instance transforms.
Distinct primitives now share one indexed draw when their material and
ordered scene-node instance sequence match. A two-primitive textured glTF
fixture verifies the reduction to one draw per frame on both backends.
An opt-in `wednesday render --benchmark` mode now reports warm-up-excluded
draw/instance counts and CPU submission timing, plus geometry, texture, and
instance upload payload sizes, as well as GPU duration-query time for shadow
and main passes. A 64-primitive deterministic fixture verifies exact
batched/unbatched RGBA readback equality and a reduction from 64 indexed draws
to one draw. Its test output reports CPU submission and GPU time for comparison.

The full 32-test CTest suite passes with the renderer enabled in both Debug
and Release; all 18 D3D12/Vulkan graphics integrations pass in each
configuration. The renderer-disabled Debug suite also passes all 13 tests.
The GPU render tests require exactly one indexed draw per frame for the
two-primitive fixture.

**Exit gate:** representative repeated and compatible primitive workloads
reduce draw submissions without changing output, backed by a larger synthetic
workload and pixel-level checks. The 64-primitive workload passes that
correctness gate; a Release asset/backend/light-count baseline matrix is
recorded in the
[showcase/final gates note](PHASE_5_SHOWCASE_AND_FINAL_GATES_DESIGN.md).
The older controlled Debug comparison remains in
[the batching/light design note](PHASE_5_BATCHING_LIGHTING_DESIGN.md).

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

**Current status:** up to four validated directional lights and an ambient
term are implemented with metallic/roughness factor shading and one optional
1024x1024 directional shadow map using 3x3 PCF. The shadow projection fits
prepared scene bounds; a selected light casts shadows while other lights
remain unshadowed. The bird and katana fixtures exercise textured paths on
D3D12 and Vulkan. Deterministic readback tests verify direct illumination and
shadow darkening on both backends. GPU validation sweeps 1, 2, and 4 lights,
checks the four-light visible response, and reports GPU duration-query timing
without imposing a noisy monotonicity threshold. CPU validation rejects more
than four lights and invalid shadow indices.

The Release 1/2/4-light GPU timing sweep for both imported assets and backends,
plus the 64-primitive batch comparison, is recorded in the final-gates and
batching/light design notes. These demonstrate measurable workloads, not
general performance claims.

### 5. Evaluate whether a render graph is warranted

Evaluate whether a small render graph/pass scheduler is justified by explicit
dependencies, resource transitions, transient lifetimes, or resize handling.
Prefer the smallest design that solves observed needs. Do not make a generic
graph a prerequisite for materials or basic instancing.

**Decision:** evaluated and deferred. The optional shadow depth pass always
precedes the main pass, which samples its map; current resource transitions
and lifetimes are explicit and there is no reordering, transient aliasing, or
complex reuse to schedule. Revisit when additional independent passes or
resource-lifetime complexity create a concrete problem. Details are in the
[showcase/final gates note](PHASE_5_SHOWCASE_AND_FINAL_GATES_DESIGN.md).

## Testing and CLI

- Keep default `wednesday test` and CTest headless and deterministic.
- Extend CPU tests for frame extraction, culling inputs, material validation,
  batch formation, instance data, and light-list preparation.
- Keep GPU tests separately labelled and capability-gated. Test device and
  swap-chain creation, bounded frames, imported fixtures, resize, and clean
  shutdown; include benchmark-metric checks and the sandbox client’s bounded
  startup path, and surface logs and clear skip reasons.
- Provide CLI workflows to render a named fixture/asset with an explicit
  backend and bounded frame count, and to run repeatable rendering benchmarks.
  CLI failures must return non-zero and identify import, device, pipeline,
  resource, or presentation failures.
- Benchmark runs require a scene, explicit total frame count, and at least one
  measured frame after warm-up; the timing window excludes `Present`, while
  upload payload categories are reported separately.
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
