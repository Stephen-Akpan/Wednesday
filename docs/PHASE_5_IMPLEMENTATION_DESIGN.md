# Phase 5 implementation slice design

## Engine input bus foundation

### Public API and dependencies

- Add engine-owned key/mouse code enums and typed key, mouse-button, cursor,
  scroll, and focus events. Keep GLFW and platform codes out of `wednesday_core`;
  the renderer adapter translates GLFW callbacks into these events.
- Add an `InputBus` owned by `EngineContext`. Producers may post events from
  any thread; the engine owner thread dispatches the pending batch in order.
- Provide ordered callback subscriptions with explicit subscription IDs, plus
  down/pressed/released state queries and per-dispatch mouse/scroll deltas.
  Subscription changes made by a callback apply to later events. Avoid the
  legacy singleton, global callback names, and mutable handled flag.
- Route renderer-sandbox keyboard controls through the bus so the new API is
  exercised by the existing interactive client.

### Ownership, threading, and lifetime

- `InputBus` captures its owner thread when constructed. Posting is
  thread-safe; dispatch, subscriptions, and state queries are owner-thread-only.
- Dispatch snapshots the pending event count before invoking callbacks.
  Events posted during dispatch are therefore delivered on the next call;
  callbacks run without holding the producer-queue mutex. If a callback
  throws, remaining queued events stay available for the next dispatch.
- `EngineContext` owns the bus for its lifetime. GLFW callbacks only translate
  and enqueue events; input state and renderer controls remain on the renderer
  owner thread. No worker calls graphics APIs or reads mutable scene state.
- Transient pressed/released edges and mouse/scroll deltas reset at each
  dispatch; held keys/buttons persist. Losing focus releases all held inputs.

### Serialization impact

No scene or project format changes. Input events, subscriptions, and current
input state are runtime-only.

### Verification

- Add headless tests for ordered dispatch, callback subscriptions, held and
  transient key/button state, focus-loss release, mouse deltas, and events
  posted from another thread.
- Run the input suite and full headless CTest suite without graphics enabled.
- Build the optional renderer and rerun bounded D3D12/Vulkan sandbox tests to
  verify the GLFW-to-InputBus path remains independent of the core API.

### Verification result

- The input suite passed 6/6, and headless CTest passed 10/10 in both Debug
  and Release.
- The optional renderer and sandbox built in both configurations. All four
  bounded D3D12/Vulkan integrations passed in Debug and Release.
- Automated sandbox coverage confirms initialization and clean bounded
  shutdown. Manual key, mouse, and focus interaction remains outstanding.

## Material-compatible primitive batching

### Public API and dependencies

- Extend CPU render-scene preparation to concatenate distinct primitive
  geometries into one indexed batch when they use the same material and the
  same ordered set of scene-node instances.
- Preserve per-primitive UVs, local vertex positions, index correctness, and
  the existing per-instance clip transforms. Rebase indices within each new
  batch and validate combined vertex/index ranges before GPU upload.
- Keep batching CPU-only in `wednesday_core`; do not expose Diligent or GLFW
  types, alter imported asset formats, or merge materials whose indices differ.
- This is a conservative compatibility rule: separate node-transform
  sequences remain separate batches. Broader cross-node/material batching and
  performance claims require a benchmark.

### Ownership, threading, and lifetime

- Scene preparation owns the temporary grouping and produces the same
  immutable `RenderSceneData` snapshot consumed by the renderer.
- Existing repeated-mesh instances retain one geometry range and multiple
  transforms. Compatible distinct primitives share one concatenated geometry
  range and the matching transform list.
- GPU buffers, material bindings, and draw submission remain renderer-owned
  and renderer-thread-only; no serialization or worker-pool changes.

### Serialization impact

No scene or project format changes. Batches are transient prepared render data.

### Verification

- Add CPU cases proving compatible primitives merge and preserve rebased
  indices, UVs, material, and instance transforms.
- Prove incompatible materials or node-instance sequences stay separate, and
  malformed combined ranges still fail validation.
- Keep the two-primitive fixture for CPU batching tests; use Sponza in bounded
  D3D12/Vulkan render, benchmark, sandbox, and TestApp integrations.

### Verification result

- CPU preparation and importer tests confirm two distinct compatible
  primitives become one indexed batch with rebased indices; material or
  instance-sequence mismatches remain separate.
- Render, benchmark, and sandbox integrations use Sponza and assert 25 material
  batches per frame (125 draws across five frames); TestApp integrations verify
  the Sponza update loop renders five frames on both backends.
- Debug and Release CTest pass 19/19, including all eight D3D12/Vulkan GPU
  integrations.

## Phase 4 graphics integration and resize probe

### Public API and dependencies

- Extend the engine-owned renderer smoke options with an optional one-shot
  window resize probe: request a logical window size after a specified
  rendered frame. Keep GLFW and Diligent types private to `Renderer.cpp`.
- Replace the renderer result's untyped success-only outcome with an
  engine-owned status that distinguishes success, ordinary failure, and an
  unavailable graphics environment. The CLI maps only environment
  unavailability to exit code 77, which CTest recognizes as skipped.
- Add `--resize-after N --resize-to WIDTHxHEIGHT` to the optional render CLI.
  Require both options, validate positive dimensions and frame ordering, and
  report whether the requested framebuffer resize was observed and how many
  indexed draws were submitted.
- Register backend-labelled GPU integration tests only when both the
  renderer and an explicit `WEDNESDAY_ENABLE_GRAPHICS_TESTS` option are
  enabled. Keep the default headless CTest suite independent of display/GPU
  availability.

### Ownership, threading, and lifetime

- GLFW window changes, framebuffer observation, swap-chain resizing, scene
  re-preparation, rendering, and presentation remain on the renderer owner
  thread.
- The probe changes only the GLFW window size; it does not transfer or
  recreate ownership of the window, swap chain, device, or scene.
- Keep imported CPU scene data immutable through the smoke. Do not send
  Diligent objects or mutable scene state to worker threads.
- Classify missing window/display, unsupported runtime backend, and inability
  to create the requested backend device/swap chain as environment
  unavailability. Pipeline, buffer, scene-preparation, resize verification,
  and premature-close errors remain test failures rather than skips.

### Serialization impact

No scene or project format changes. Resize probe and frame-count options are
transient CLI/integration-test controls and are not serialized.

### Verification

- Build and run the focused CPU `render-data` tests and the normal headless
  CTest suite with the renderer disabled.
- Configure with `WEDNESDAY_BUILD_RENDERER=ON` and
  `WEDNESDAY_ENABLE_GRAPHICS_TESTS=ON`; build Debug and run the
  `graphics`-labelled D3D12/Vulkan tests on Windows, or Vulkan on Linux.
- Confirm each GPU test renders the imported fixture, observes the requested
  resize, completes its bounded run, and exits cleanly. In an unavailable
  environment, CTest must report a skip with the renderer diagnostic.
- Build the optional renderer in both Debug and Release configurations, then
  run the opt-in D3D12/Vulkan integration tests. Record a separate pixel-level
  content check if one is added; successful draw submission alone does not
  prove the sampled material output is correct.

## Immutable scene submission and GPU resource validation

### Public API and dependencies

- Add a CPU-only validator for prepared `RenderSceneData`. Verify non-empty
  triangle geometry, index bounds, finite clip-space positions, and finite
  normalized colors before GPU buffer creation.
- Keep the prepared CPU snapshot owned and read-only through validation and
  buffer upload. Keep Diligent object types private to `Renderer.cpp`.
- Do not add a GPU resource cache yet. The current CLI submits one static
  scene per renderer invocation and has no cross-invocation resource reuse;
  per-run resources are the smallest correct lifetime. Revisit handles or
  caching when independent frames actually share meshes/materials.

### Ownership, threading, and lifetime

- Scene preparation and validation run on the calling thread before data is
  submitted to the renderer. GPU buffers and pipelines are created, replaced,
  and released on the renderer owner thread.
- The vertex/index buffers and pipeline remain local to one renderer run and
  alive through its submitted frames. Flush the immediate context before
  returning; declaration/destruction order releases those resources before
  the swap chain, context, and device.
- Resize replaces only the aspect-ratio-dependent vertex buffer. The immutable
  index buffer remains valid for the duration of the run.

### Serialization impact

No scene or project format changes; this validates existing transient render
data only.

### Verification

- Add CPU tests for valid data and malformed indices, topology, positions,
  colors, and empty payloads.
- Run headless CTest and the opt-in Debug D3D12/Vulkan integration tests.
- Build the optional renderer in Debug and Release and run the labelled GPU
  integration tests on available backends. Keep pixel-level output validation
  separate from draw-submission checks.

## Realtime renderer sandbox client

### Public API and dependencies

- Add an optional `wednesday_renderer_sandbox` client target, built only with
  `WEDNESDAY_BUILD_RENDERER=ON`. It loads a glTF/GLB scene through the existing
  worker-pool asset pipeline, then runs the renderer until the window closes.
- Add an engine-owned interactive-scene options type with backend, window
  size, and an optional frame limit. A null frame limit means interactive
  mode; a finite limit provides bounded GPU-test startup coverage.
- Add a small engine-owned orthographic view description (yaw, pitch, and
  scale) to CPU scene preparation. Keep GLFW polling and Diligent dynamic
  buffer mapping private to the renderer implementation.
- Provide keyboard orbit/zoom and Escape-to-close controls in the sandbox.
  This is a renderer development client, not a general input subsystem or
  game framework.

### Ownership, threading, and lifetime

- The client owns the imported `shared_ptr<const CpuStaticScene>` for the
  entire renderer call. The asset pipeline and worker pool shut down after
  publication and before the window/device loop begins.
- GLFW, view input, scene re-preparation, dynamic vertex-buffer updates,
  Diligent calls, and presentation remain on the renderer owner thread.
- The per-run pipeline and index buffer are immutable; the vertex buffer is
  dynamic and updated only when camera input or framebuffer size changes.
  Flush before destruction and retain the existing device-resource release
  ordering.
- Keep the client out of the default headless target and test suite.

### Serialization impact

No scene or project format changes. Backend, initial window size, frame limit,
and view controls are transient client settings.

### Verification

- Add CPU tests proving view changes affect prepared vertices and invalid
  view values fail explicitly.
- Build the optional sandbox target and run backend-labelled, frame-bounded
  sandbox startup tests alongside the existing renderer integration tests.
- Keep the default headless CTest suite independent of the renderer and
  windowing system. Manually launch without a frame limit, exercise the
  controls, resize, and close the window on each available backend.

### Verification result

- MSVC Debug and Release builds completed for the optional renderer and
  sandbox client. Headless CTest passed 10/10, and all four bounded graphics
  tests passed in each configuration across D3D12 and Vulkan.
- The first GPU run exposed that the dynamic instance buffer was only mapped
  when the view changed. Since Diligent discards dynamic buffer contents at
  each frame boundary, the renderer now uploads instance transforms before
  every scene draw; both backends pass after the fix.
- The bounded tests verify backend startup, imported-scene drawing, resize,
  and sandbox startup/shutdown. Interactive controls and pixel-level material
  output have not been manually verified.

## Base-color materials, textures, and repeated-mesh instancing

### Public API and dependencies

- Preserve the CPU-only asset boundary. Extend imported base-color material
  data with the glTF sampler's min/mag filters and U/V address modes. Keep
  decoded image bytes in `CpuStaticScene`; no Diligent or GLFW types enter
  `wednesday_core`.
- Extend prepared render data to retain local positions and UV0, unique mesh
  index ranges, per-material references, and per-instance clip transforms.
  Repeated references to the same primitive become one instanced draw batch.
- The renderer uploads base-color images as RGBA8 sRGB textures, applies the
  base-color factor, and supports opaque and alpha-mask materials. Metallic /
  roughness lighting and blended transparency remain explicit unsupported
  features with diagnostics rather than implied PBR support.
- Record indexed draw and submitted-instance counts so the sandbox can expose
  whether repeated references reduce draw submissions.

### Ownership, threading, and lifetime

- Asset workers continue to decode images and produce immutable CPU scenes.
  Texture conversion/upload, sampler and binding creation, buffer updates,
  draws, and destruction remain on the renderer owner thread.
- GPU textures are shared by image index for one renderer invocation;
  material bindings own references to their texture view, sampler, and
  immutable factor buffer. No cross-run cache or GPU handle is introduced.
- Mesh/index data and instance transforms are uploaded to renderer-owned
  buffers. Interactive view/resize changes update only the instance buffer.
  Flush the context before releasing per-run resources and keep their lifetime
  inside the device/swap-chain scope.

### Serialization impact

No scene or project serialization changes. Materials, decoded images,
samplers, batches, and instance transforms are transient imported/render
data.

### Verification

- Add CPU tests for sampler import/defaults, UV preservation, material/image
  references, alpha-mask data, malformed batch ranges, and two nodes sharing
  one mesh producing one batch with two instances.
- Keep headless asset/render-data tests independent of graphics dependencies.
- Reuse the embedded-texture glTF fixture in bounded D3D12/Vulkan sandbox
  tests. Run those GPU tests and manually verify textured output when the
  optional renderer can be linked; compile-only checks are not GPU validation.

### Verification result

- MSVC Debug and Release optional-renderer builds completed. Headless CTest
  passed 10/10 in each configuration; all four bounded graphics tests passed
  for each configuration across D3D12 and Vulkan, exercising the embedded
  texture, indexed instancing, resize, and sandbox startup/shutdown paths.
- Pixel-level readback has not been added, so the GPU tests do not assert the
  exact sampled color or alpha-mask pixels. Interactive camera controls also
  still need a manual check.

## Repeatable renderer benchmark metrics

### Public API and dependencies

- Add an opt-in warm-up count to bounded scene rendering and return an
  engine-owned benchmark result. Existing render and sandbox calls remain
  unchanged unless benchmarking is explicitly requested.
- Count measured frames, prepared batches, indexed draws, and submitted
  instances. Accumulate CPU scene-preparation time and CPU frame-submission
  time; stop submission timing immediately before `Present` so VSync does not
  dominate the number.
- Report initial vertex/index geometry payload, RGBA texture payload (including
  the renderer's white fallback texture), and per-measured-frame instance
  payload separately. These describe CPU data passed to Diligent, not internal
  driver staging or GPU memory residency.
- Require a static scene, an explicit bounded frame count with at least one
  frame after warm-up, and no resize probe. Keep renderer/GPU measurements out
  of the default headless test suite.

### Ownership, threading, and lifetime

- Metrics are accumulated synchronously on the renderer owner thread around
  existing preparation, upload, and draw work; they add no worker activity,
  resource ownership, or serialization state.
- Warm-up frames execute normally and contribute to the existing overall
  renderer counters, but not to measured draw/instance totals, instance upload
  bytes, or average CPU submission time.

### Serialization impact

No scene or project format changes. Benchmark options and results are
transient CLI and renderer-run data.

### Verification

- Add opt-in backend-labelled benchmark integration tests using the two-
  primitive fixture, asserting measured-frame draw totals after warm-up.
- Run the benchmark manually with a larger representative glTF/GLB scene on
  D3D12 and Vulkan when available. Record asset, build, backend, and GPU/driver
  with results; do not make a performance claim from the test fixture.

### Verification result

- Debug and Release benchmark GPU integrations pass on D3D12 and Vulkan.
  Sponza threshold-based corridor material/shadow checks pass on both
  backends. A documented Release baseline records stable draw/payload metrics
  and environment-specific CPU timings.
