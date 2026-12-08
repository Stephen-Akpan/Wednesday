# Phase 5 implementation slice design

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
- Run the optional renderer in Release configuration when build capacity
  permits; the Phase 4 static-mesh Release check remains a separate carry-over
  until verified.
