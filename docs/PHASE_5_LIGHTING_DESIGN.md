# Phase 5 lighting vertical slice

## Scope

Use the new `tests/fixtures/bird.glb` asset to move the renderer beyond its
unlit base-color path. The asset contains one mesh (24,968 vertices and 19,002
triangles), a base-color texture that decodes to 64 MiB, and authored vertex
normals. It is intentionally useful for testing textured geometry and
real-world upload cost, but it does not exercise metallic/roughness maps.

Implement up to four engine-owned directional lights, ambient illumination,
metallic/roughness factor shading, and one directional shadow map assigned to
an optional light index. Keep Diligent/GLFW private to `wednesday_renderer`;
leave the default headless core independent of graphics. The legacy `Light3D`,
`LightGPUData`, and directional shadow implementation were inspected as
behavioral and API references, not copied as a design constraint.

The initial supported material subset is glTF base-color factor/texture plus
metallic and roughness factors. The katana fixture has since driven support
for linear metallic-roughness textures (blue metallic, green roughness).
Normal/occlusion/emissive maps, punctual lights from glTF, Forward+ culling,
and blended alpha remain unsupported and must stay explicit in
diagnostics/documentation.

## Public API and data flow

- Add a renderer-owned `SceneLighting` value with a validated list capped at
  four lights, normalized direction-to-light data, non-negative linear
  light color/intensity, ambient contribution, and an optional shadow-light
  index.
- Extend CPU render vertices with imported normals and render instances with
  inverse-transpose normal transforms plus light-space clip transforms.
- Extend CPU preparation/validation to reject invalid light inputs, non-finite
  normals/transforms, and singular instance transforms. Fit the directional
  shadow projection to the prepared static-scene bounds.
- Extend material constants with metallic/roughness factors and add one
  frame-lighting buffer. Keep render batches, lights, and prepared matrices
  immutable for a renderer submission; no scene or material serialization
  changes.
- Add a renderer-owned depth-tested directional shadow pass and sample its
  depth result in the main material pass. Resources are created, updated,
  submitted, flushed, and released on the renderer owner thread.

## Ownership and threading

Asset workers continue to decode the base-color image and publish an immutable
`CpuStaticScene`. CPU scene preparation builds normal/light transforms on the
caller. The renderer owner thread owns the shadow texture/views, pipeline,
frame-lighting buffer, material bindings, and all GPU work. Workers do not
access graphics objects or scene nodes.

The shadow map is transient per renderer run and has one fixed documented
resolution. There is no cross-frame GPU resource cache or serialization
impact. Unsupported maps are not silently sampled as if they were present.

## Verification

- Add CPU tests for normal preservation, inverse-transpose transforms under
  non-uniform scale, light-space bounds, and invalid light/transform inputs.
- Add a headless CTest import check for `bird.glb`.
- Add the katana as a material-rich import and render fixture; its
  metallic-roughness map must remain linear and its unsupported normal map
  must be diagnosed.
- Use `bird.glb` and the katana in bounded D3D12/Vulkan render and benchmark
  integrations; retain the small fixture for sandbox lifecycle tests.
- Build and run the headless suite with rendering disabled, then Debug and
  Release renderer builds and bounded D3D12/Vulkan tests.
- Use deterministic synthetic-scene readback assertions for direct-light and
  shadow response on D3D12/Vulkan; do not rely on exact screenshot matching.
- Sweep 1, 2, and 4 directional lights on both backends and report GPU
  duration-query measurements without asserting noisy timing monotonicity.

## Implementation and verification status

Implemented: the importer generates area-weighted vertex normals when a glTF
primitive has no `NORMAL` attribute and imports metallic-roughness texture
slots/samplers. CPU scene preparation applies inverse-transpose normal
transforms and fits the directional shadow projection to scene bounds. The
renderer samples the metallic-roughness map's blue/green channels as linear
metallic/roughness multipliers. It uses Cook-Torrance/GGX factor shading,
ambient and up to four directional lights, plus a 1024x1024 R32 shadow target
with depth testing and 3x3 PCF sampling. Only the selected directional light
contributes to that shadow map; other lights remain unshadowed. Lighting
constants are remapped for each frame because Diligent dynamic-buffer contents
are frame-scoped.

The bird and katana import/CPU tests and bounded D3D12/Vulkan render and
benchmark integrations cover the base-color and metallic-roughness material
resources. Synthetic pixel tests also verify directional-light response, shadow
darkening, and visible differences between one and four lights on both
backends. A 1/2/4-light benchmark sweep reports duration-query measurements.
Pixel-level assertions for the imported assets remain open.
Normal/occlusion/emissive maps, punctual glTF lights, Forward+ culling, and
alpha blending remain unsupported.
