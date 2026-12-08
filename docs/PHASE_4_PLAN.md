# Phase 4 — Diligent renderer foundation

## Status

The opt-in `wednesday_renderer` target builds DiligentCore's D3D12/Vulkan
backends and GLFW. The CLI supports both a bounded clear/present smoke and
rendering an imported static glTF/GLB scene through a shared indexed,
vertex-color pipeline. CPU-side scene preparation has headless tests, and
three-frame D3D12 and Vulkan static-asset smokes pass on the development
machine. The implementation slice is complete, but Phase 4 verification is
not fully closed. Opt-in, backend-labelled GPU integration tests now exercise
an imported-scene draw and resize; both D3D12 and Vulkan pass locally in
Debug. The optional-renderer Release build was attempted serially but
exhausted disk space during Diligent Vulkan compilation; pixel-level
confirmation of visible output also remains outstanding. The remaining
verification work is tracked in [`PHASE_5_PLAN.md`](PHASE_5_PLAN.md).
Materials, lighting, shadows, batching,
and renderer-system capabilities are Phase 5 scope, not Phase 4 defects.

## Goal

Create the first visible rendering vertical slice using **DiligentCore** as
Wednesday's graphics API layer. Keep renderer code independent of D3D12 and
Vulkan details where Diligent already provides a common interface, while
retaining explicit backend selection and native-window integration at the
platform boundary.

The Phase 4 outcome is a small static scene rendered to a window, with a CLI
smoke workflow and tests that continue to run on headless machines. It is not
a port of the legacy renderer or a feature-complete rendering system.

## Evidence and decisions

- The legacy `RenderDriver` creates Diligent devices, contexts, swap chains,
  buffers, and pipelines for both D3D12 and Vulkan. Its platform window
  handling is separate and currently has a Windows/GLFW implementation.
- Legacy `RenderingManager` contains substantial higher-level features
  (forward-plus lighting, shadows, debug views, and editor integration).
  Those are useful references, but are out of scope for the first new renderer
  slice.
- The new `wednesday_core` is deliberately headless. Diligent types and
  graphics dependencies must not enter its public headers, scene model,
  asset data, or CLI test runner.
- The project pins DiligentEngine at
  `45f0b9525d840b1d44ddd3e5f5dbaf0f7eaad13f`, with DiligentCore at
  `9952102db9d4beaadcb40aef5372dc71e0f8dc09` and DiligentTools at
  `e628e1ac5e9c1d7315d4e983e52cdcd098e7fd4c`. Recursive Git submodules retain
  the required dependency revisions.
- GLFW is pinned through DiligentSamples' submodule at
  `b35641f4a3c62aa86a0b3c983d163bc0fe36026d`.
- DiligentEngine's top-level CMake enables Tools, FX, and Samples by default.
  The Wednesday CMake integration disables Tools, FX, Samples, docs, and
  DiligentCore tests, building only the DiligentCore pieces needed by the
  renderer.
- The checked-in DiligentEngine license is Apache-2.0. Preserve its license
  and notices when registering the dependency.

## Proposed architecture

### Target and dependency boundaries

- Keep `wednesday_core` and the `wednesday test`, `validate`, and `inspect`
  workflows buildable without a graphics device or window.
- Add a separate renderer target (proposed name `wednesday_renderer`) that
  depends on DiligentCore and a small platform-window interface. Do not link
  graphics libraries into the headless core.
- Keep Diligent interfaces private to the renderer implementation. Expose
  engine-owned operations and diagnostics rather than `IRenderDevice`,
  `IDeviceContext`, or Diligent resource pointers to scene/game code.
- Use the existing DiligentEngine checkout as the source of truth. Before
  implementation, register it reproducibly as a pinned Git submodule,
  including its required submodule revisions; do not copy binaries or
  silently update the vendor checkout.
- Build only the required DiligentCore module and supported backend targets.
  On Windows, target D3D12 and Vulkan; on Linux, target Vulkan. Keep backend
  selection explicit at renderer startup, with D3D12 as the Windows default
  and Vulkan available as an opt-in smoke target. Backend availability and
  the presence of a runtime driver are separate checks.
- Reuse GLFW for the initial window/surface adapter, matching the legacy
  implementation. Keep it behind the platform boundary so changing the
  window library later does not affect asset, scene, or renderer-facing APIs.
  Pin its source/version as part of implementation rather than relying on an
  unspecified system installation.

### Threading, ownership, and lifetime

- The renderer/window have one owning thread for device/context operations,
  swap-chain operations, GPU resource creation/destruction, command submission,
  and presentation.
- The bounded worker pool may prepare immutable CPU frame data (such as
  visibility results or packed upload bytes) from snapshots. Worker tasks must
  not capture Diligent device/context/resource pointers, windows, or mutable
  scene nodes.
- Phase 4 does not use Diligent deferred contexts or concurrent GPU submission.
  Add them only after profiling and after defining synchronization and resource
  ownership rules.
- Imported assets remain immutable CPU data. The renderer creates and owns
  GPU-side representations on its owner thread; a GPU resource must not outlive
  its device. Destroy submissions, wait for outstanding GPU work, release
  renderer resources/swap chains, then release the device and factory.
- Resize and minimize events must be handled without presenting stale-size
  resources or blocking worker threads.

### First rendering slice

1. Initialize the selected Diligent backend and create one window/swap chain.
2. Clear and present a frame with validation and actionable diagnostics.
3. Draw one indexed, vertex-colored or basic-material triangle/mesh using a
   shared renderer path for D3D12 and Vulkan.
4. Upload one `CpuStaticScene` mesh from the Phase 3 asset pipeline and render
   it with a basic camera and depth buffer. If the real glTF importer is not
   ready, use a small synthetic CPU mesh only for the early backend bring-up;
   it does not satisfy the final asset-to-screen acceptance check.
5. Add a bounded frame-count option so the render smoke command can exit
   deterministically after a requested number of frames.

Keep the first material model deliberately small. Defer lighting, shadows,
forward-plus, post-processing, editor viewports, GUI integration, skeletal
animation, and GPU timing infrastructure.

## CLI and verification plan

- Add a separate graphics command or executable (proposed CLI form:
  `wednesday render <scene> --backend d3d12|vulkan --frames N`). It must report
  backend/device initialization failures and return non-zero; it must not
  silently substitute another backend or present an empty success.
- Keep ordinary `wednesday test` hardware-independent. Add CPU tests for
  render-frame preparation, draw-data construction, transforms, and asset
  upload descriptions without requiring Diligent or a display.
- Add separately labelled graphics integration tests for backend
  initialization, swap-chain creation, resize, a bounded render, and clean
  shutdown. They may be skipped only with a clear reason when no compatible
  adapter/display is available.
- Provide a CLI smoke command for local use and CI. A windowed smoke may use a
  small fixed-frame run; do not require automated screenshot matching as the
  first correctness gate.
- Verify Debug and Release CMake builds. Verify the headless tests still run
  without a graphics device. Run D3D12 integration on Windows and Vulkan on
  every platform/runner where a Vulkan SDK, loader, and usable device are
  available.

## Work sequence

1. **Dependency registration:** confirm the observed Diligent revisions,
   license notices, nested submodules, build settings, and reproducible
   checkout strategy. Add CMake options to avoid DiligentTools, DiligentFX,
   samples, and documentation unless a proven requirement emerges.
2. **Renderer specification:** record public engine API, Diligent/private
   header boundaries, platform-window ownership, thread affinity, GPU resource
   lifetime, and verification targets before editing renderer headers/source.
3. **Backend bring-up:** build the minimal required DiligentCore targets; add
   the window adapter and D3D12/Vulkan initialization/surface paths. Render a
   clear-only frame and verify resize/shutdown.
4. **Common draw path:** add basic shader/pipeline setup, vertex/index buffers,
   camera constants, and one indexed draw. Keep backend-specific branches at
   creation/surface boundaries, not in scene traversal.
5. **Asset integration and CLI:** upload a Phase 3 CPU static scene on the
   renderer thread; add the bounded render CLI and explicit failure reporting.
6. **Verification:** run headless Debug/Release tests, graphics-independent
   renderer unit tests, and backend-labeled integration smoke tests.

The initial implementation contract and lifetime/verification details are in
[`PHASE_4_IMPLEMENTATION_DESIGN.md`](PHASE_4_IMPLEMENTATION_DESIGN.md).

## Acceptance criteria

- Headless engine targets and tests do not link to DiligentCore or require a
  display/GPU.
- The Diligent dependency is reproducibly pinned, including its required
  submodules; only required DiligentCore modules are built.
- D3D12 and Vulkan use the same engine-level draw path, with backend-specific
  creation and native surface handling isolated at boundaries.
- A real imported static mesh can be uploaded and rendered with a camera,
  depth testing, resize handling, and clean shutdown.
- GPU operations remain on the renderer owner thread; worker jobs operate only
  on owned CPU snapshots/data.
- CLI errors distinguish unsupported/unavailable backend, device creation,
  surface creation, and asset upload/import failures.
- Debug and Release builds pass; headless CTest passes without GPU access;
  supported backend smoke tests pass on appropriate hardware.

## Phase 3 prerequisite and scope gate

The CPU pipeline, production static glTF/GLB importer, and `wednesday import`
command are implemented. The current renderer uploads and draws static
triangle geometry with material base-color factors; textures, PBR lighting,
and alpha modes are reported as unsupported and remain out of scope for this
slice.

## Verification carry-over

- Backend-labelled GPU integration tests now exercise backend/swap-chain
  startup, a bounded imported-scene draw, resize, and shutdown. Tests are
  opt-in and report environment unavailability as a CTest skip.
- D3D12 and Vulkan integration tests pass locally in Debug, including a
  30-frame run and a verified framebuffer/swap-chain resize.
- Re-run the optional renderer in Release configuration; the recent mesh
  rendering changes have only been verified in Debug.
- Successful scene runs now report and require indexed-draw submission.
  Pixel-level confirmation of visible output remains open; use readback or a
  similarly robust check if practical, not brittle screenshot matching.

## Explicitly deferred

- Forward-plus lighting, shadows, render graph/frame graph, and post-processing.
- Editor ImGui, viewport rendering, gizmos, and in-game UI.
- Render-thread split, deferred contexts, multi-queue scheduling, or arbitrary
  worker-thread graphics API calls.
- Hot reload, GPU residency/eviction policy, streaming, and device-loss
  recovery beyond a clear fatal diagnostic.
- Porting the legacy `RenderingManager` or its resource manager wholesale.
