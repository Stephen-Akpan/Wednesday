# Metallic-roughness lighting design

## Public API and dependencies

- Add an engine-owned directional-light value (world-space ray direction,
  linear RGB color, and intensity) with a small validated maximum.
- Preserve glTF base-color factors/textures and add metallic-roughness factors
  and the packed linear texture (G = roughness, B = metallic).
- Carry mesh normals and per-instance inverse-transpose normal transforms in
  CPU-prepared render data; keep Diligent types private to the renderer.
- Implement a direct-light Cook-Torrance/GGX shader for dielectric and metallic
  materials. Environment-map reflections, shadows, normal maps, and tone mapping
  remain out of scope for this first slice.

## Ownership and lifetime

- Importer owns CPU decoded image/material data in the immutable scene asset.
- Scene preparation validates geometry, material factors, image references,
  normals, and lights before renderer resource creation.
- Renderer owns separate sRGB base-color and linear data textures, samplers,
  material constants, the shared dynamic lighting buffer, and GPU resources.
- Directional-light and view constants are updated on the renderer thread.

## Serialization

No scene/project serialization changes: the current importer-to-renderer path
is transient and the material/light data is not serialized by the renderer.

## Verification

- Add headless tests for light validation, normals and packed metallic/roughness
  texture metadata.
- Import the supplied Katana GLB and run bounded D3D12/Vulkan GPU smoke tests.
- Move the graphics render-test workload to the Sponza scene after its asset is
  present in the workspace; do not silently substitute another scene.
