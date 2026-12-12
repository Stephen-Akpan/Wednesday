# Free-look camera design

## Public API and dependencies

- Add an engine-owned `Wesd::rendering::Camera` value type for world position,
  yaw/pitch, and perspective projection parameters. Camera basis and movement
  use the existing `Wesd::math` types.
- Add `FreeLookCameraController` as a stateless input adapter over `InputBus`:
  hold the right mouse button to look, use WASD to move, Space/Control for
  vertical movement, and Shift for faster movement.
- Allow `InteractiveSceneOptions` to carry an optional camera and enable the
  free-look controller. Keep automatic bounds-fit/orbit rendering as the
  default for existing callers.
- Extend prepared instance clip transforms with homogeneous W so perspective
  projection works on both renderer backends. TestApp starts at the center
  corridor of Sponza by default and continues to run its `Project` frame
  lifecycle.
- Camera and controller code must not include GLFW or Diligent headers.

## Ownership and lifetime

`Camera` and `FreeLookCameraController` own no external resources. TestApp
provides a camera by value for the duration of the synchronous render call;
the renderer owns its active copy and controller state. Input remains
owner-thread-only through `InputBus`. The GPU vertex/index buffers remain
immutable; camera changes update per-instance transforms.

## Serialization impact

None. The first free-look camera is transient application/render state, not a
serialized scene node or project setting.

## Verification

- Add headless tests for camera basis, rotation limits, local movement, invalid
  projection data, and perspective clip transforms.
- Run TestApp with Sponza on D3D12 and Vulkan, checking bounded frame completion
  and that camera movement is driven by the existing input bus.
- Keep `--scene` overrides and existing automatic-fit renderer callers
  working.
