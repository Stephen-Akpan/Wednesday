# Phase 5 metallic-roughness texture slice

## Scope and public data

Extend the backend-independent glTF material description with an optional
metallic-roughness image reference and its sampler. Keep base-color and
metallic-roughness texture data in the existing decoded CPU scene; no Diligent
types enter the asset or public headers. Import glTF metallic from the
texture's blue channel and roughness from its green channel, multiplying each
by its material factor. Texture data is linear, unlike the sRGB base-color
texture.

The katana GLB is the integration fixture: seven primitives share a material
that references base-color, metallic-roughness, and normal textures. Add the
metallic-roughness path while keeping normal-map usage explicit as unsupported
until tangent-space basis support is designed and implemented.

## Ownership and serialization

The importer owns CPU decode and publishes immutable image/material data.
Renderer-thread code owns linear GPU texture resources, samplers, shader
bindings, and uploads. No scene/project serialization changes are needed.
Texture resource creation and binding remain scoped to one renderer run.

## Verification

- Assert the katana's shared primitive material, image slots, sampler, and
  prepared batch in CPU tests.
- Register a headless CTest import check for the katana fixture.
- Render and benchmark it in bounded D3D12/Vulkan integrations; retain the
  bird integration for the larger decoded image and vertex workload.
- Run headless and renderer-enabled Debug/Release tests. Synthetic GPU
  readback checks validate base-color and metallic/roughness response on both
  backends; the katana's exact appearance remains unchecked pixel-by-pixel.

## Implementation status

The CPU material model and importer now carry the optional metallic-roughness
image and sampler. The renderer uploads base-color images as sRGB and
metallic-roughness images as linear UNORM, then multiplies the glTF factors by
the texture's blue metallic and green roughness channels. The katana's normal
and occlusion slots remain explicit importer warnings.

The katana is covered by importer/preparation tests and bounded D3D12/Vulkan
render and benchmark CTests. Debug and Release renderer suites and the
renderer-disabled Debug suite pass. Synthetic GPU tests additionally verify
visible base-color texture and metallic/roughness-map response on both
backends. A pixel-level assertion against the katana's specific appearance
remains future work.
