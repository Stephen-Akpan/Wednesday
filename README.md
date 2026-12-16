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
- **Headless physics:** pinned Jolt Physics backend with fixed-step static,
  kinematic, and dynamic bodies; box, sphere, and capsule shapes; impulses;
  pose synchronization; and raycasts. Physics body nodes are serialized in
  project scenes. Physics transforms require unit scale without shear.
  Character controllers and contact events are not implemented.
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
Animation, skinning, and editor features remain unsupported.

## Build and test

### Requirements

- Windows x64 with Visual Studio 2022 C++ tools and Windows SDK
- CMake 3.20 or newer
- Git, including submodule support
- Internet access on the first configure to fetch the pinned JSON and Jolt
  dependencies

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

### Optional third-party model fixtures

Third-party 3D models are not distributed in this repository. To run the
asset-specific Sponza, Katana, or normal-map examples, supply files under their expected names in `tests/fixtures`:
`sponza.glb`, `katana.glb`, and `cube_-_normal_map_test.glb`. Model-backed
tests are registered only when their corresponding local asset exists. The
small Wednesday-authored glTF fixtures remain in the repository for repeatable
headless tests. 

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
asset failures remain failures. Scene-specific Sponza and third-party normal
map tests are only registered when their optional local models are present.

Run the interactive sandbox with a glTF or GLB scene:

```powershell
C:\wednesday-render-build\Debug\wednesday_renderer_sandbox.exe `
  .\tests\fixtures\sponza.glb --backend d3d12 --workers auto
```

The Sponza file must be supplied locally. Use `--backend vulkan` to select
Vulkan, or `--frames 30` for a bounded run. Arrow keys orbit the view, `-` and
`=` zoom, and Escape closes the window. GLFW events are translated into the
engine input API before the controls read input state.

Build and run the `TestApp` target with a locally supplied scene. For example,
to inspect Sponza from its main corridor with a free-look camera, directional
lights, and shadows:

```powershell
C:\wednesday-render-build\Debug\TestApp.exe `
  --scene .\tests\fixtures\sponza.glb --backend d3d12
```

If no scene is provided, TestApp uses local Sponza when available and otherwise
falls back to the bundled triangle. Use a licensed local `katana.glb` with
`--scene` to select Katana, `--backend vulkan` to
select Vulkan, or `--frames 30` for a bounded run. Hold the right mouse button
to look; WASD moves, Space/Control move vertically, Shift moves faster, and
Escape closes. Use `--shadow-test` for a procedural cube-over-floor scene that
isolates directional shadow artifacts. To save a depth visualization and the
corresponding final frame, pass `--capture-shadow <directory>`; this writes
`shadow-map.bmp` and `final-render.bmp` after the first rendered frame. With
`--shadow-test`, add `--verify-shadow-output` to assert broad depth-map
coverage, visible floor and cube materials, and a compact shadow in the
captured pixels.
To test alpha blending, run
`TestApp --scene .\tests\fixtures\alpha_blend.gltf --capture-shadow .\build\alpha-capture --verify-alpha-output`.
To check normal-map lighting, run
`TestApp --scene .\tests\fixtures\cube_-_normal_map_test.glb --capture-shadow .\build\normal-map-capture --verify-normal-output`.
The normal-map cube is an optional third-party fixture by
[MrTomas](https://sketchfab.com/MrTomas), licensed
[CC BY 4.0](https://creativecommons.org/licenses/by/4.0/); obtain and attribute
it according to those terms. Perspective views render three stabilized
cascades; orthographic views use a scene-fitted single map. Alpha-blended
materials are sorted back-to-front, do not write depth, and do not cast
shadows.
Pass `--environment-map .\tests\fixtures\studio_small_09_2k.hdr` to enable
HDR environment reflections; when combined with `--shadow-test`, the cube is
made metallic to make reflections easier to inspect. The
[Studio Small 09 HDRI](https://polyhaven.com/a/studio_small_09) is by Poly Haven
and released under [CC0](https://creativecommons.org/publicdomain/zero/1.0/).
`TestApp` derives from `Wesd::Project` and implements the same
`initialise`/`process`/`finalise` lifecycle shape as legacy clients. The
interactive renderer invokes `process` every frame; `--frames` is optional and
exists for automated tests.

The manifest-driven `Wednesday Runtime` target loads a serialized project
scene, resolves static-mesh paths under the project asset root, and applies
manifest window and renderer settings. Run the bounded fixture with:

```powershell
& 'C:\wednesday-render-build\Debug\Wednesday Runtime.exe' `
  --project .\tests\fixtures\runtime-d3d12.wproj.json --frames 3
```

The equivalent Vulkan fixture is `runtime-vulkan.wproj.json`. Both fixtures
are used by the bounded D3D12/Vulkan runtime integration tests.

Run a repeatable, bounded renderer benchmark against a scene:

```powershell
C:\wednesday-render-build\Debug\wednesday.exe render `
  .\tests\fixtures\sponza.glb `
  --backend d3d12 --frames 120 --workers 1 `
  --benchmark --warmup-frames 20
```

This example requires a locally supplied Sponza model.
The frame count includes warm-up frames. Benchmark CPU submission time excludes
`Present` (and therefore VSync waiting); upload payloads report scene geometry,
texture, and measured per-frame instance data, not driver staging overhead.
Record the asset, backend, build configuration, and GPU/driver alongside results
when comparing runs. The recorded [Sponza Release baseline](docs/SPONZA_BENCHMARK_BASELINE.md)
uses 20 warm-up frames and 100 measured frames on the current Windows machine;
timings are observations rather than performance promises.

## Architecture and verification

The renderer is optional: the engine core and ordinary test suite do not
require a window, graphics SDK, or GPU. The headless core includes the Jolt
physics backend. GPU resource creation, updates, and submission stay on the
renderer thread; worker threads handle CPU-side asset work. The input bus
accepts queued events across threads and dispatches them on its owning thread.
The project runtime loads versioned project and scene files, owns world
lifecycle, and feeds immutable world snapshots to the renderer. Character
controllers, contact events, audio, scripting, and editor features remain
unsupported.
Projects can configure physics defaults through `ProjectConfig::physics_world`;
the project manifest does not yet serialize physics-world settings.

The Windows x64 Debug and Release configurations build with MSVC. The test
suite covers the headless core and optional D3D12/Vulkan runtime, material,
shadow, and environment checks. Asset-specific render tests depend on local
third-party models. The [Sponza benchmark record](docs/SPONZA_BENCHMARK_BASELINE.md)
documents its hardware, methodology, draw counts, and timing results; those
timings are environment-specific and are not performance guarantees.

For the next hands-on renderer work, see the
[profiling and performance metrics development guide](docs/RENDERER_PROFILING_GUIDE.md).
