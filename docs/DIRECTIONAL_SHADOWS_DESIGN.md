# Directional shadow design

## Scope and public API

- Add a `casts_shadows` flag to engine-owned `DirectionalLight`. The first
  shadow implementation supports at most one shadow-casting directional light;
  invalid multiple-caster configurations fail validation rather than silently
  selecting a light.
- Render three 2048 x 2048 depth-array slices for perspective cameras, using
  practical logarithmic/uniform splits over the nearer of the camera far clip
  and 200 world units. Fit each slice to its camera-frustum segment, extending
  each slice into the previous split's 10% transition interval. Stabilize its
  light-space center to texels and blend into the next slice over that interval.
  Orthographic views retain one scene-fitted map.
- Use a stable light-space basis, scene-fitted depth range, normalized-depth
  bias, and 3 x 3 PCF. Support only one directional shadow caster; point/spot
  shadows and configurable quality controls remain out of scope.
- Carry per-instance world transforms and per-view cascade transforms in the
  prepared render data. Use the same cascade matrix for the depth-only pass and
  receiver lookup.
- Preserve alpha-mask cutouts in the depth pass. Alpha-blended materials are
  sorted back-to-front, blended with depth testing and no depth writes, and do
  not cast shadows.
- Expose shadow draw counts in renderer results so backend integration tests
  can verify that the extra pass submitted geometry.

## Ownership and lifetime

The renderer creates the shadow texture, its depth and shader-resource views,
sampler, pipeline, and material bindings on the renderer owner thread. These
resources are scoped to one synchronous renderer run and released with the
other scene GPU resources. Each frame renders the shadow depth pass before the
main pass; Diligent resource transitions are requested at render-target binds
and material resource commits. The scene and prepared CPU frame data own no GPU
resources.

## Serialization impact

None. Directional lights and their shadow flags are transient render options,
not scene-serialized properties.

## Verification

- Headless tests cover shadow transform fitting, texel stabilization, vertical
  light directions, practical cascade split ordering, the orthographic
  fallback, invalid light directions, and the one-caster limit.
- Build and run bounded Sponza and cube-over-floor TestApp integrations on
  D3D12 and Vulkan, asserting main-frame completion and all three shadow
  passes. The cube-over-floor capture checks the first cascade and final frame.
- Exercise an imported alpha-blend fixture on both backends and verify its
  captured intermediate-color pixels. Manually inspect cascade transitions,
  shadow coverage, bias, acne, and overlapping transparent materials;
  automated checks do not establish general visual quality.
