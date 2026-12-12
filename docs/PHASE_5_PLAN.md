# Phase 5 — Renderer maturity

## Status

Complete. The Phase 5 renderer and sandbox build in MSVC Debug
and Release. Headless tests retain the small fixtures, while the bounded
renderer, benchmark, sandbox, and TestApp GPU integrations use Sponza on D3D12
and Vulkan. Debug and Release CTest each pass 29/29. The cube-over-floor
shadow fixture has pixel-level GPU output checks on both backends. Perspective
views now use three stabilized directional-shadow cascades with transition
blending;
orthographic views retain a fitted single map. Alpha-blended materials use
back-to-front draws, straight-alpha blending, and disabled depth writes. The
alpha fixture checks captured intermediate-color pixels on D3D12 and Vulkan.
Optional Radiance HDR equirectangular environment maps contribute roughness-mip
reflections and coarse diffuse ambient lighting; the current reflection
prefilter remains an approximation, not complete specular IBL. glTF normal
textures use a derivative-built tangent frame and have D3D12/Vulkan fixture
checks. Threshold-based Sponza corridor material and shadow-map checks run on
both backends. The corridor camera and interactive controls have been manually
verified.

The renderer sandbox's controls now use the engine-owned `InputBus`: GLFW
callbacks enqueue typed input events, and the renderer consumes held-key state
after dispatching on the owner thread. The bus also supports key/button edge
queries, mouse motion/scroll state, focus-loss release, and ordered event
subscriptions; it has no serialization impact.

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
fixture renders through D3D12 and Vulkan, and headless scene-preparation tests
pass. The first Phase 5 implementation now registers opt-in, labelled GPU
integration tests for backend/device and swap-chain startup, bounded
imported-scene drawing, resize, and shutdown. Tests remain outside the default
headless CTest suite, and report environment unavailability as a CTest skip.

The Debug and Release optional-renderer builds and bounded D3D12/Vulkan
integration tests are now verified locally. Scene runs require and report
indexed-draw submission, but a draw call does not prove visible pixels. A
controlled readback/content assertion remains desirable; avoid fragile
screenshot matching.

The earlier D3D12 and Vulkan smoke results are now supplemented by repeatable
GPU integration coverage. Textures, a full material model, instancing/batching,
lighting, shadows, and a render graph were explicitly deferred by Phase 4 and
are Phase 5 work, not Phase 4 defects.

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
Debug and Release builds completed, and all four bounded graphics tests passed
for both D3D12 and Vulkan on the current Windows machine. Decide whether
pixel-level output verification is practical without brittle screenshot
comparison.

**Exit gate:** repeatable D3D12 and Vulkan integration runs where available,
or an explicit recorded skip reason; optional-renderer Debug and Release builds
verified; headless CTest remains GPU-independent. A pixel-level content check
remains desirable but is not a gate if it requires fragile capture matching.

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
handling, and bounded GPU tests are implemented. TestApp now defaults to
Sponza with a perspective free-look camera configured at the corridor center,
facing along +X; the `Project` frame lifecycle remains active. Camera basis,
movement, rotation limits, and perspective projection have focused CPU tests.
The bounded TestApp GPU integrations render Sponza successfully on D3D12 and
Vulkan. An `EngineContext`-owned input bus drives the controls; its six focused
tests pass in Debug and Release. The initial corridor view and interactive
camera controls have been manually verified.

### 2. Implement the initial material system

Upload and sample base-color textures and support base-color factors. Add the
metallic-roughness inputs needed for a basic physically based material, then
support alpha modes deliberately rather than enabling blending globally.
Document unsupported inputs and color-space conversion.

**Current status:** base-color factors and sRGB textures are uploaded and
sampled; metallic/roughness factors and packed linear G/B textures are imported
and shaded with direct directional-light Cook-Torrance/GGX BRDF; glTF min/mag
filtering and U/V wrap modes are retained; opaque, alpha-mask, and alpha-blend
rendering are implemented. Blended draws are sorted back-to-front, use
straight-alpha blending, and do not write depth. Sponza is used by the renderer, benchmark, sandbox, and TestApp GPU
integrations on D3D12 and Vulkan. Normal maps and threshold-based Sponza
material/shadow verification are implemented.
The initial environment-map reflection path and supported Radiance HDR workflow
are described in [`ENVIRONMENT_MAP_DESIGN.md`](ENVIRONMENT_MAP_DESIGN.md).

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
ordered scene-node instance sequence match. Sponza GPU integrations exercise
its 25 compatible material batches per frame (125 indexed draws over five
frames); small fixtures remain for headless importer and CPU tests. An opt-in
`wednesday render --benchmark` mode now reports warm-up-excluded
draw/instance counts and CPU submission timing, plus geometry, texture, and
instance upload payload sizes. Backend-labelled GPU tests validate the reported
draw totals and fixed payloads. A documented Sponza Release baseline is
recorded for D3D12 and Vulkan. Broader cross-node batching is deferred beyond
Phase 5.

Headless CTest continues to use small fixtures. Bounded render, benchmark,
sandbox, and TestApp GPU integrations use Sponza on both D3D12 and Vulkan.

**Exit gate:** representative repeated and compatible primitive workloads
reduce draw submissions without changing output, backed by measurements on
larger scenes and pixel-level or equivalent visual checks. Record hardware and
asset details before treating benchmark output as a performance baseline.

### 4. Add lighting and shadows

Introduce a small, well-defined light model and a basic shadow path. Start
with a minimal light type and shadow map that exercise the needed render
passes; expand to point/spot lights only with explicit limits and validation.
Use the previous engine's Forward+ and shadow implementation as reference,
not as a mandate to copy its resource caps or architecture.

Add Forward+ tiled light culling after scenes and benchmarks demonstrate that
the simpler light path is a bottleneck. Select tile size, limits, and fallback
behavior from measurements and documented GPU constraints.

**Current status:** one directional light can cast shadows through three
2048 x 2048 depth-array slices with 3 x 3 PCF. Perspective cameras use
practical logarithmic/uniform splits capped at 200 world units or the camera
far clip, with texel-stabilized per-cascade bounds and transition blending.
Orthographic views fit one map to the transformed scene. The depth pass
respects alpha-mask materials; blended materials are transparent and do not
cast shadows. Multiple shadow-casting lights are rejected explicitly.
Bounded Sponza GPU integrations and cube-over-floor pixel checks pass on
D3D12 and Vulkan. Threshold-based Sponza corridor material and shadow-map
checks also pass on both backends. The visual corridor and shadow checks are
complete. Point/spot shadows and finer cascade tuning are deferred beyond
Phase 5.

**Exit gate:** inspect shadow coverage and bias on representative scenes, add
pixel-level or equivalent output verification where practical, and benchmark
the shadow pass before expanding its light and filtering limits.

### 5. Introduce a render graph when multiple passes need it

The main color/depth and shadow passes now exist. Evaluate a small render
graph/pass scheduler when pass dependencies, resource transitions, transient
lifetimes, or resize handling become difficult to manage directly. Prefer the
smallest design that solves those observed needs. Do not make a generic graph
a prerequisite for materials or basic instancing.

**Exit gate:** pass ordering and resource lifetime are explicit and tested;
adding a pass does not require hidden global ordering or backend-specific
logic in scene traversal.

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
