# Normal Map Shading Design

## Public API and dependencies

- Extend `assets::CpuMaterial` with the glTF normal image index, sampler, and
  normal scale. The existing texture coordinate support remains limited to
  `TEXCOORD_0`.
- Import core glTF `normalTexture` metadata in `GltfStaticSceneImporter`.
- Build the tangent frame per fragment from world-position and UV derivatives.
  This supports meshes with or without a glTF `TANGENT` attribute and avoids
  changing the shared vertex and instance buffer formats.
- Treat normal-map images as linear data and apply the glTF normal scale to
  the sampled tangent-space X/Y components before normalization.

## Ownership and lifetime

- `CpuStaticScene` continues to own decoded `CpuImage` data; a material stores
  only an image index and sampler settings.
- Renderer scene GPU resources own uploaded normal textures and samplers.
  Material bindings reference those resources for the lifetime of the scene
  GPU resources, following the existing base-color and metallic-roughness path.

## Serialization impact

- No `.scene.json` or `.wproj` format changes: this renderer consumes imported
  glTF `CpuStaticScene` data directly, and those project formats do not
  serialize these material fields.
- Unsupported normal texture coordinate sets remain explicit importer errors.

## Verification

- Add importer and CPU validation coverage for normal texture references,
  sampler settings, scale, and invalid image data.
- Import the downloaded `cube_-_normal_map_test.glb` fixture and verify its
  mapped lighting on D3D12 and Vulkan; retain the compact generated glTF fixture
  for deterministic normal texture and scale coverage.
- Rebuild and run the complete Debug and Release CTest suites.

The downloaded cube asset identifies its source as “Cube - Normal map test” by
MrTomas on Sketchfab and its license as CC BY 4.0 in the embedded glTF metadata.
