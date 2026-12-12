# Alpha blending and cascaded-shadow design

## Public API and data flow

- Keep glTF materials in the CPU asset model. Scene preparation separates
  opaque/masked batches from blended draws and orders blended instances
  back-to-front for the active view.
- Use a separate straight-alpha pipeline for blended draws: depth test on,
  depth writes off. Blend materials do not cast into the directional shadow
  map; opaque and alpha-mask casters keep their existing behavior.
- Keep the prepared camera/light projection data engine-owned. Perspective
  cameras use three cascades with practical split distances and a transition
  blend; orthographic views retain one fitted shadow map.
- Store three depth layers in one texture array. Render each cascade before
  the main pass and select/blend the appropriate cascade in the receiver
  shader. Preserve the existing optional shadow capture by capturing its
  nearest cascade.
- Normal maps remain optional for this slice. They require a separate
  importer, tangent-frame, texture-space, and GPU validation pass; do not
  silently claim support if alpha blending and cascades consume the slice.

## Ownership and lifetime

The renderer owns the transparent pipeline, cascade depth-array texture and
views, dynamic cascade constants, material bindings, and GPU buffers on the
renderer thread. CPU scene preparation owns only immutable draw ordering and
cascade transforms. All GPU resources remain scoped to one renderer run.

## Serialization impact

None. Alpha mode and textures are imported from glTF as before; cascade count,
split distances, and transparent sorting are transient render data.

## Verification

- Add CPU tests for transparent draw ordering, opaque/mask separation,
  perspective cascade split ordering and finite transforms, and the
  one-cascade orthographic fallback.
- Add an alpha-blended fixture and exercise it through bounded D3D12 and
  Vulkan TestApp integrations when available.
- Run existing shadow output checks on both backends, plus the full Debug and
  Release CTest suites. GPU draw submission is not a substitute for checking
  transition seams and transparent compositing in a rendered capture.
