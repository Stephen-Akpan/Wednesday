# Phase 5 showcase and final gates

## Public API and boundaries

Keep the renderer API and scene/project formats unchanged. Extend only the
renderer sandbox CLI with `--showcase`, which imports the checked-in bird and
katana fixtures, composes their CPU scenes with independent root transforms,
and adds a rough floor receiver. The showcase selects one angled directional
shadow light and a modest ambient term. The existing per-asset sandbox mode
remains available.

The katana's imported vertex normals are finite and unit length. Its material
is explicitly double-sided and includes a normal texture that the importer
already reports as unsupported. Implement the glTF double-sided shading rule
by reversing the interpolated normal on back-facing fragments for double-sided
materials. Keep the existing vertex normals and metallic/roughness texture;
do not replace or rewrite the fixture.

## Ownership and lifetime

Import each fixture through the existing worker-backed `AssetPipeline`.
Compose owned `CpuStaticScene` data on the client thread by offsetting node,
mesh, material, and image references; parent each imported root under a
transformed group. GPU objects remain private to `wednesday_renderer` and
remain owned by its existing render-thread lifetime.

Pixel validation imports the fixture data independently and compares captured
frames for textured versus untextured materials and lit versus ambient-only
lighting. It uses bounded color/coverage thresholds rather than golden
screenshots. Benchmark baselines use fixed assets, backend, frame count,
warm-up, and light counts; timings are documented as machine-specific
observations, not pass/fail thresholds.

## Render-graph evaluation

The renderer currently has two ordered passes: an optional directional-shadow
depth pass followed by the main scene pass. The main pass samples the shadow
map, so the dependency is a single fixed edge; Diligent resource transitions,
the swap-chain target, and per-run resource lifetimes are already explicit.
There is no pass reordering, transient aliasing, or conditional resource
reuse to schedule. A general render graph would add indirection without
solving an observed problem, so defer implementation. Revisit when another
independent pass, transient-resource reuse, or more complex resize/lifetime
dependencies are added.

## Serialization and verification

No scene/project serialization changes are expected. Verify:

- CPU import checks for finite, normalized katana normals and the
  double-sided/unsupported-normal-map material metadata.
- D3D12/Vulkan readback tests for the imported bird base-color texture and
  katana metallic/roughness map, including direct-light response and
  double-sided back-face normal handling.
- Bounded D3D12/Vulkan showcase runs that include all three scene components
  and exercise shadow draws.
- Release benchmark runs for bird and katana at 1, 2, and 4 directional lights,
  with 20 warm-up and 100 measured frames.
- Renderer-enabled Debug/Release suites and the renderer-disabled headless
  suite.

## Final gate results

The imported-fixture pixel checks passed on both backends. On D3D12 and Vulkan,
the bird showed 11,920 base-texture-responsive pixels and 918
direct-light-responsive pixels; the katana showed 6,799 metallic/roughness-
responsive pixels. A synthetic reversed-winding scene changed 33,124 pixels
when double-sided normal handling was enabled. The existing katana remains a
useful fixture: its normals are normalized and most sampled triangle corners
agree with winding, but some primitives contain opposed or mixed samples.
Keep the asset for now; double-sided handling corrects the back-face rule, but
does not recreate its unsupported normal map or repair all authored normals.

The six-frame showcase completed on D3D12 and Vulkan with 54 indexed draws and
54 shadow draws per run (nine scene draws per frame: one bird, seven katana
primitives, and the floor). The model-scale values are baked into the
showcase's CPU-owned geometry and node translations, leaving invertible
transforms for renderer preparation.

## Shadow darkness investigation

The showcase's broad dark region was caused by the shadow pipeline's
instanced-vertex input layout, not by a finite/spot-like light projection or
shadow bias. The shadow pass reads only the three shadow-transform rows from
`RenderInstance`; automatic offsets laid this subset out starting at byte zero,
where the camera clip-transform rows reside. The actual shadow rows are at
`offsetof(RenderInstance, shadow_transform_x/y/z)` (96, 112, and 128 bytes in
the current layout).

The shadow input elements now specify those offsets and the full
`sizeof(RenderInstance)` stride. An overhead directional-light readback test
compares shadowed and unshadowed pixels and rejects implausibly large shadow
coverage. The shadowed area is now localized to the projected occluders, and
the floor is visibly lit with the showcase's original angled light.

Controlled visual checks also reduced the floor bounds from ±4 to ±2 and
raised ambient illumination from 0.06 to 0.2, independently. The smaller floor
made the same world-space bird and katana shadows occupy a larger fraction of
the receiver; it did not shrink their world-space footprint or indicate a
projection defect. Raising ambient made shadowed regions less dark but did not
change the shadow footprint. Both diagnostic changes were reverted. The
metallic katana still has limited environmental reflections because the
renderer does not yet provide image-based lighting; that is separate from the
shadow-layout bug.

The D3D12 and Vulkan pixel-validation integrations pass with the explicit
shadow offsets and overhead-light coverage check.

Release benchmark matrix: 120 total frames, 20 warm-up, 100 measured; Intel
UHD Graphics 620 on Windows x64. D3D12 reported driver 27.20.100.9664; Vulkan
reported API 1.2.177 and driver 0.402.1472. CPU submission and GPU render
columns are average microseconds per measured frame. GPU render includes the
shadow and main passes and excludes Present.

| Asset | Backend | Lights | CPU us/frame | GPU us/frame |
|---|---:|---:|---:|---:|
| Bird | D3D12 | 1 | 137.090 | 36189.320 |
| Bird | D3D12 | 2 | 130.400 | 21693.170 |
| Bird | D3D12 | 4 | 152.230 | 21809.320 |
| Bird | Vulkan | 1 | 145.300 | 20968.290 |
| Bird | Vulkan | 2 | 154.230 | 20985.740 |
| Bird | Vulkan | 4 | 128.980 | 21592.650 |
| Katana | D3D12 | 1 | 156.160 | 5668.260 |
| Katana | D3D12 | 2 | 153.310 | 7841.360 |
| Katana | D3D12 | 4 | 177.230 | 11482.440 |
| Katana | Vulkan | 1 | 124.160 | 9168.880 |
| Katana | Vulkan | 2 | 141.640 | 8661.230 |
| Katana | Vulkan | 4 | 140.930 | 8808.010 |

Bird uploads comprise 1,027,000 geometry bytes, 67,108,868 texture bytes,
and 14,400 instance bytes per measured frame. Katana uploads comprise
161,276 geometry bytes, 8,388,612 texture bytes, and 100,800 instance bytes
per measured frame. Timings are local observations only: the integrated GPU
is memory constrained, and the bird's 64 MiB base-color texture plus noisy
GPU timer results make these values unsuitable as portable performance
targets.

## Render-graph decision

Defer a general render graph. The current renderer has only an optional
directional-shadow depth pass followed by the main scene pass, with one fixed
dependency and explicit resource transitions/lifetimes. There is no pass
reordering, transient aliasing, or complex resource reuse to schedule. Revisit
when another independent pass or a real resource-lifetime problem exists.
