# Phase 4 implementation slice design

## Initial windowed clear-frame slice

### Public API and dependencies

- Add a separate, opt-in `wednesday_renderer` target. Keep the existing
  `wednesday_core`, import pipeline, and normal CLI test runner free of
  DiligentCore and window-system links.
- Expose only engine-owned options, backend identifiers, and a result carrying
  an explicit diagnostic. Keep Diligent interfaces and GLFW handles private to
  the renderer implementation.
- Use the pinned DiligentCore D3D12 and Vulkan backends and the GLFW submodule
  already pinned by DiligentSamples. Disable DiligentTools, DiligentFX,
  DiligentSamples, docs, and DiligentCore tests for the Wednesday build.
- The initial `render` CLI path creates a window/swap chain, clears and
  presents a bounded number of frames, then exits. It is not a mesh-rendering
  acceptance milestone; shader, mesh, camera, and Phase 3 asset upload remain
  subsequent work.

### Ownership, threading, and lifetime

- `run_clear_frames` is synchronous and must be called on the thread that owns
  GLFW, the window, Diligent device/context, and swap chain.
- Do not pass Diligent or GLFW objects to the worker pool. No worker jobs are
  needed for this slice.
- Teardown is ordered: flush the immediate context, release the swap chain,
  context and device, destroy the window, then terminate GLFW. The renderer
  reports unsupported backends and initialization failures rather than
  silently selecting another backend.
- A zero-sized/minimized framebuffer does not trigger a resize or stale-size
  present. The bounded frame option allows deterministic CLI shutdown.

### Serialization impact

No scene or project format changes. The clear color and frame count are
runtime smoke options, not serialized scene properties.

### Verification

- Configure and build the default project with the renderer disabled; run the
  full headless CTest suite without requiring a graphics device or display.
- Configure with `WEDNESDAY_BUILD_RENDERER=ON`, build the renderer and CLI,
  and run a fixed-frame D3D12 smoke test on Windows.
- Run a Vulkan smoke test when a Vulkan loader, compatible device, and display
  are available. Backend/device/display failures must be explicit and nonzero.
- Keep GPU integration checks separate from CPU-only tests.

## Static-scene mesh draw slice

### Public API and dependencies

- Add graphics-independent `RenderSceneData` and a preparation function in
  `wednesday_core`. It accepts immutable `CpuStaticScene` data and an aspect
  ratio, applies node transforms, validates instances/indices/material
  references, and returns one indexed vertex-color draw.
- Fit a simple orthographic preview camera to the transformed scene bounds.
  Store clip-space positions in prepared CPU vertices so the common Diligent
  path needs no backend-specific camera buffer or shader matrix convention.
- Add `run_scene_frames` to the optional renderer API. It accepts the prepared
  CPU scene input and options, while all Diligent objects remain private to
  `Renderer.cpp`.
- `wednesday render [asset.gltf|asset.glb] --backend d3d12|vulkan [--frames N]`
  imports an optional asset through `AssetPipeline`; with no asset it retains
  the clear-only smoke mode.
- Use one shared HLSL vertex-color pipeline, immutable vertex/index buffers,
  depth testing, and the same indexed draw sequence for D3D12 and Vulkan.
  Base-color factors are shown as unlit colors. Textures, PBR lighting, and
  alpha blending/masking remain explicitly unsupported and are reported.
- Match shader stage interfaces and the minimal PSO setup against the legacy
  `DebugRenderer` path as well as Diligent samples; the old `RenderDriver`
  provides the established resource-creation/submission boundary, while the
  new renderer keeps those objects private to its implementation.

### Ownership, threading, and lifetime

- Asset parsing remains on the existing bounded worker pool and publishes
  immutable CPU data on the CLI owner thread. The renderer is called only
  after successful publication.
- Scene flattening and GPU buffer/pipeline creation run on the renderer owner
  thread for this slice. No worker receives a Diligent object or mutable node.
- Device, context, swap chain, pipeline, and buffers remain alive through all
  draws and are released before GLFW/window teardown.

### Serialization impact

No scene or project format changes. The fit-to-bounds preview camera is
transient and has no serialized settings.

### Verification

- Add CPU tests for transformed/instanced geometry, camera fitting, material
  color propagation, and malformed indices without Diligent or a display.
- Keep headless Debug/Release CTest independent of the renderer option.
- Build the optional Diligent target and render the real static triangle
  fixture with bounded D3D12 and Vulkan runs where available.
