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
  supports glTF sampler settings and alpha masking, instances repeated
  references to the same primitive, and batches compatible same-material
  primitives that share a node-instance sequence.
- **Initial lighting:** glTF metallic/roughness factors and packed G/B texture
  channels are shaded with a Cook-Torrance/GGX direct-light model and up to
  four directional lights. Base-color images are sampled as sRGB; packed
  material data is sampled linearly. One directional light can cast
  three-cascade perspective shadows or one scene-fitted orthographic shadow
  map. Alpha-blended materials are depth-sorted and composited with
  straight-alpha blending. glTF tangent-space normal maps are sampled in
  linear space with a derivative-built tangent frame. Optional HDR environment
  reflections are supported.
- **CLI and tests:** headless build and test commands, asset import and scene
  inspection tools, plus opt-in, bounded GPU integration tests.
- **Renderer benchmark:** opt-in bounded runs report warm-up-excluded draw and
  instance counts, shadow draw counts, CPU preparation/submission time, and
  scene upload payloads.

The initial lighting path supports direct directional-light specular and
diffuse response, alpha-mask and sorted alpha-blend materials, three cascaded
directional shadow maps for perspective views, and optional HDR environment
reflections. Normal maps use `TEXCOORD_0` with per-fragment tangent frames.
Animation, skinning, and editor features remain unsupported. See the
[Phase 5 renderer plan](docs/PHASE_5_PLAN.md) for scope and remaining work.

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
  .\tests\fixtures\sponza.glb --backend d3d12 --workers auto
```

Use `--backend vulkan` to select Vulkan, or `--frames 30` for a bounded run.
Arrow keys orbit the view, `-` and `=` zoom, and Escape closes the window.
GLFW events are translated into the engine input API before the controls read
input state.

Build and run the `TestApp` target to inspect Sponza from its main corridor with
a free-look camera, directional lights, and shadows:

```powershell
C:\wednesday-render-build\Debug\TestApp.exe --backend d3d12
```

Use `--scene .\tests\fixtures\katana.glb` to select Katana, `--backend vulkan`
to select Vulkan, or `--frames 30` for a bounded run. Hold the right mouse
button to look; WASD moves, Space/Control move vertically, Shift moves faster,
and Escape closes. Use `--shadow-test` for a procedural cube-over-floor scene
that isolates directional shadow artifacts. GPU integration tests continue to
cover Sponza as well. To save a depth visualization and the corresponding final
frame, pass `--capture-shadow <directory>`; this writes `shadow-map.bmp` and
`final-render.bmp` after the first rendered frame. With `--shadow-test`, add
`--verify-shadow-output` to assert broad depth-map coverage, visible floor and
cube materials, and a compact shadow in the captured pixels.
To test alpha blending, run
`TestApp --scene .\tests\fixtures\alpha_blend.gltf --capture-shadow .\build\alpha-capture --verify-alpha-output`.
To check normal-map lighting, run
`TestApp --scene .\tests\fixtures\cube_-_normal_map_test.glb --capture-shadow .\build\normal-map-capture --verify-normal-output`.
The cube fixture is “Cube - Normal map test” by MrTomas, licensed CC BY 4.0:
https://sketchfab.com/3d-models/cube-normal-map-test-3c0b79b9e3b5433991d5074a6a80241c.
Perspective views render three stabilized shadow cascades; orthographic views
use a scene-fitted single map. Alpha-blended materials are sorted
back-to-front, do not write depth, and do not cast shadows.
Pass `--environment-map .\tests\fixtures\studio_small_09_2k.hdr` to enable
HDR environment reflections; when combined with `--shadow-test`, the cube is
made metallic to make the reflections easier to inspect.
`TestApp` derives from `Wesd::Project` and implements the same
`initialise`/`process`/`finalise` lifecycle shape as legacy clients. The
interactive renderer invokes `process` every frame; `--frames` is optional and
exists for automated tests.

Run a repeatable, bounded renderer benchmark against a scene:

```powershell
C:\wednesday-render-build\Debug\wednesday.exe render `
  .\tests\fixtures\sponza.glb `
  --backend d3d12 --frames 120 --workers 1 `
  --benchmark --warmup-frames 20
```

The frame count includes warm-up frames. Benchmark CPU submission time excludes
`Present` (and therefore VSync waiting); upload payloads report scene geometry,
texture, and measured per-frame instance data, not driver staging overhead.
Record the asset, backend, build configuration, and GPU/driver alongside results
when comparing runs. The recorded [Sponza Release baseline](docs/SPONZA_BENCHMARK_BASELINE.md)
uses 20 warm-up frames and 100 measured frames on the current Windows machine;
timings are observations rather than performance promises.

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
  [implementation design](docs/PHASE_5_IMPLEMENTATION_DESIGN.md)
- [Phase 6 game application and client runtime plan](docs/PHASE_6_PLAN.md)

The Phase 6 application host now owns engine-context and project lifecycle
management for headless/bounded clients. Renderer and window integration remains
the next Phase 6 slice.

Recent Windows x64 verification includes Debug and Release headless builds,
the complete Debug CTest suite, and bounded D3D12/Vulkan render, benchmark,
sandbox, and TestApp integrations using Sponza. The tests verify startup,
Sponza material batching, shadow pass submission, resize, clean shutdown,
and threshold-based corridor pixels. The opt-in benchmark reports stable
payload/draw metrics and a documented representative Release baseline.
The corridor camera and interactive input were manually verified.
