# Wednesday

**A C++20 game engine in active development, focused on a clean headless core,
asynchronous asset processing, and a cross-backend renderer.**

Wednesday is a new engine informed by an earlier project of the same name. It
is being designed as a fresh codebase; compatibility with the earlier engine
and its games is not a goal.

> **Project status:** experimental. APIs and file formats may change. The
> current work is a tested engine foundation and renderer sandbox, not a
> production-ready engine or editor.

## What works today

- **Headless engine core:** C++20 math, scene hierarchy and lifecycle,
  deferred scene replacement, and versioned project/scene JSON.
- **Asynchronous assets:** a bounded worker pool and CPU-only glTF/GLB static
  scene importer. Import work stays off the rendering thread; published scene
  data is immutable.
- **Input foundation:** an `EngineContext`-owned typed `InputBus` with
  thread-safe event posting, owner-thread dispatch, key/button state, and
  mouse and focus events.
- **Renderer sandbox:** optional DiligentCore renderer with D3D12 and Vulkan
  backends. It imports static scenes, draws base-color textures and factors,
  samples linear metallic-roughness textures and factors, supports glTF sampler
  settings and alpha masking, instances repeated
  references to the same primitive, and batches compatible same-material
  primitives that share a node-instance sequence. Its current lighting path
  supports metallic/roughness factors, ambient plus up to four directional
  lights (one may cast shadows), and a directional shadow map. The opt-in
  showcase combines the bird and katana fixtures with a rough floor receiver.
- **CLI and tests:** headless build and test commands, asset import and scene
  inspection tools, plus opt-in, bounded GPU integration tests with
  deterministic material/lighting pixel checks and batched-output equivalence
  checks on D3D12 and Vulkan.
- **Renderer benchmark:** opt-in bounded runs report warm-up-excluded draw and
  instance counts, CPU preparation/submission time, GPU shadow/main-pass
  duration, and scene upload payloads.

The renderer's first lighting slice uses Cook-Torrance/GGX shading with
metallic/roughness factors and linear metallic-roughness textures, one ambient
and up to four directional lights, and a 1024x1024 directional shadow map with
3x3 PCF filtering. Missing glTF vertex normals are generated from triangle geometry.
Double-sided glTF materials reverse their interpolated normal on back-facing
fragments.
Normal, occlusion, and emissive maps, punctual glTF lights, Forward+ culling,
alpha blending, animation, skinning, and editor features remain unsupported.
The katana fixture exercises seven primitives and base-color/metallic-
roughness texture uploads on both backends; its normal map is explicitly
reported as unsupported. Its authored normals are normalized, though some
triangles disagree with their winding; the double-sided shading rule handles
back faces, but does not replace a supported normal map. GPU readback tests
verify imported bird base-color and katana metallic/roughness texture response,
as well as direct lighting and shadows, on both backends. A 64-primitive synthetic
workload verifies pixel-identical batching as indexed draws fall from 64 to 1;
a 1/2/4-light sweep checks visible response and reports GPU duration. Use
`--readback` for a bounded final-frame pixel summary. See the [Phase 5 renderer
plan](docs/PHASE_5_PLAN.md), [lighting design](docs/PHASE_5_LIGHTING_DESIGN.md),
[PBR texture design](docs/PHASE_5_PBR_TEXTURE_DESIGN.md), [readback
design](docs/PHASE_5_READBACK_DESIGN.md), and [batching/light
design](docs/PHASE_5_BATCHING_LIGHTING_DESIGN.md) and [showcase/final gates
design](docs/PHASE_5_SHOWCASE_AND_FINAL_GATES_DESIGN.md) for current scope.

The katana test asset is “Damascus Steel Katana” by AtaTan, from
[Sketchfab](https://sketchfab.com/3d-models/damascus-steel-katana-8a5a61d8876d4e85b6b776af2565da88),
licensed under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/).

## Build and test

### Requirements

- Windows x64 with Visual Studio 2022 C++ tools and Windows SDK
- CMake 3.20 or newer
- Git, including submodule support
- Internet access on the first configure to fetch the pinned JSON dependency

The optional Vulkan renderer also needs a Vulkan SDK. DiligentCore and GLFW
are brought in through the `vendor/DiligentEngine` submodule. Windows x64 is
the current verified development target.

Clone with submodules initialized:

```powershell
git clone --recurse-submodules https://github.com/Stephen-Akpan/Wednesday.git
cd Wednesday
```

For the headless build, configure, compile, and run CTest:

```powershell
cmake -S . -B C:\wednesday-build -A x64
cmake --build C:\wednesday-build --config Debug --parallel
ctest --test-dir C:\wednesday-build -C Debug --output-on-failure
```

The build directory is outside the source tree to keep generated Windows
paths short. To build Release, replace `Debug` with `Release`.

### CLI

```powershell
C:\wednesday-build\Debug\wednesday.exe --help
C:\wednesday-build\Debug\wednesday.exe test --suite input --workers 1
C:\wednesday-build\Debug\wednesday.exe import .\tests\fixtures\static_triangle.glb --workers 1
C:\wednesday-build\Debug\wednesday.exe validate .\tests\fixtures\minimal.wproj.json
C:\wednesday-build\Debug\wednesday.exe inspect .\tests\fixtures\minimal.wscene.json
```

### Optional renderer and sandbox

Configure a separate renderer build with GPU tests enabled:

```powershell
cmake -S . -B C:\wednesday-render-build -A x64 `
  -DWEDNESDAY_BUILD_RENDERER=ON `
  -DWEDNESDAY_ENABLE_GRAPHICS_TESTS=ON
cmake --build C:\wednesday-render-build --config Debug --parallel
ctest --test-dir C:\wednesday-render-build -C Debug -L graphics --output-on-failure
```

The graphics tests need a usable display and compatible GPU/driver. An
unavailable graphics environment is reported as a CTest skip; renderer or
asset failures remain failures.

Run the interactive sandbox with a glTF or GLB scene:

```powershell
C:\wednesday-render-build\Debug\wednesday_renderer_sandbox.exe `
  .\tests\fixtures\static_triangle.gltf --backend d3d12 --workers auto
```

Use `--backend vulkan` to select Vulkan, or `--frames 30` for a bounded run.
Arrow keys orbit the view, `-` and `=` zoom, and Escape closes the window.
GLFW events are translated into the engine input API before the controls read
input state.

Run the opt-in renderer showcase using the checked-in bird and katana assets,
with a directional shadow light and floor receiver:

```powershell
C:\wednesday-render-build\Debug\wednesday_renderer_sandbox.exe `
  --showcase --backend d3d12 --workers auto
```

Add `--frames 30` for an automated bounded run. The GPU integration suite
checks the showcase's nine indexed/shadow draws per frame on D3D12 and Vulkan.

Run a repeatable, bounded renderer benchmark against a scene:

```powershell
C:\wednesday-render-build\Debug\wednesday.exe render `
  .\tests\fixtures\static_two_primitives.gltf `
  --backend d3d12 --frames 120 --workers 1 `
  --benchmark --warmup-frames 20 --directional-lights 4
```

The frame count includes warm-up frames. Benchmark CPU submission time excludes
`Present` (and therefore VSync waiting); GPU duration covers the shadow and main
render passes, also excluding `Present`. `--directional-lights` accepts 1–4;
its default is one. Upload payloads report scene geometry, texture, and
measured per-frame instance data, not driver staging overhead. Record the
asset, backend, build configuration, and GPU/driver alongside results when
comparing runs. The small test fixture validates the output format, not a
performance baseline.

Capture a final frame for a quick CLI-level pixel check:

```powershell
C:\wednesday-render-build\Debug\wednesday.exe render `
  .\tests\fixtures\static_two_primitives.gltf `
  --backend d3d12 --frames 1 --workers 1 --readback
```

The readback path is opt-in and reports the number of pixels differing from
the top-left background sample. The dedicated GPU validation CTests perform
stronger, controlled checks for material, lighting, and shadow responses.

## Design and roadmap

The renderer is optional: the engine core and ordinary test suite do not
require a window, graphics SDK, or GPU. GPU resource creation, updates, and
submission stay on the renderer thread; worker threads handle CPU-side asset
work. The input bus accepts queued events across threads and dispatches them
on its owning thread.

Detailed decisions, scope, and verification notes:

- [Phase 1 plan](docs/PHASE_1_PLAN.md)
- [Phase 2 plan](docs/PHASE_2_PLAN.md)
- [Phase 3 plan](docs/PHASE_3_PLAN.md) and
  [Phase 3 implementation design](docs/PHASE_3_IMPLEMENTATION_DESIGN.md)
- [Phase 4 plan](docs/PHASE_4_PLAN.md) and
  [Phase 4 implementation design](docs/PHASE_4_IMPLEMENTATION_DESIGN.md)
- [Phase 5 renderer plan](docs/PHASE_5_PLAN.md) and
  [implementation design](docs/PHASE_5_IMPLEMENTATION_DESIGN.md),
  [PBR texture design](docs/PHASE_5_PBR_TEXTURE_DESIGN.md),
  [readback design](docs/PHASE_5_READBACK_DESIGN.md),
  [batching/light design](docs/PHASE_5_BATCHING_LIGHTING_DESIGN.md), and
  [showcase/final gates design](docs/PHASE_5_SHOWCASE_AND_FINAL_GATES_DESIGN.md)

Recent Windows x64 verification includes Debug and Release builds, the
renderer-disabled headless configuration, and bounded D3D12/Vulkan render,
benchmark, sandbox, showcase, readback, batching-equivalence, and imported
asset material/lighting tests. The GPU tests check asset loading, material
response, directional lighting and shadows, batching output/draw reduction,
light counts 1/2/4, resize, and shutdown. A Release baseline matrix for bird
and katana, both backends, and 1/2/4 lights is recorded in the
[showcase/final gates design](docs/PHASE_5_SHOWCASE_AND_FINAL_GATES_DESIGN.md);
measurements are machine-specific observations, not performance thresholds.
Manual interactive input checks remain future work.
