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
