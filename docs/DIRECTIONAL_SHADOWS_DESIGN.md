# Directional shadow design

## Scope and public API

- Add a `casts_shadows` flag to engine-owned `DirectionalLight`. The first
  shadow implementation supports at most one shadow-casting directional light;
  invalid multiple-caster configurations fail validation rather than silently
  selecting a light.
- Render one fixed-resolution (2048 x 2048) orthographic shadow map fitted to
  the transformed static scene. Use a stable light-space basis, a small
  normalized-depth bias, and a 3 x 3 PCF filter. Cascades, point/spot shadows,
  and a configurable shadow quality UI are out of scope.
- Carry the light-space clip transform per prepared instance alongside the
  existing camera transform. The same transform drives both the depth-only
  pass and shadow lookups in the material pass.
- Preserve alpha-mask cutouts in the depth pass; blended materials continue
  to follow the renderer's existing opaque fallback.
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

- Headless tests cover shadow transform fitting, vertical light directions,
  invalid light directions, and the one-caster limit.
- Build and run the bounded Sponza TestApp integration on D3D12 and Vulkan,
  asserting both main-frame completion and shadow indexed-draw submission.
- Keep existing renderer and sandbox integrations without shadow casters
  passing. Manually inspect shadow coverage, bias, and acne on Sponza; draw
  submission tests do not establish pixel-level shadow quality.
