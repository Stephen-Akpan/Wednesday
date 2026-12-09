# Wednesday

Wednesday is a new game engine project, informed by the earlier Wednesday
engine but not intended to preserve its C++ API or run Carnage unchanged.

The initial milestone is a portable, headless core with a command-line test
runner and a bounded worker pool. Windows x64 is the first target platform;
platform-specific code will be isolated behind interfaces.

## Status

Phases 1 and 2 are complete. The headless core includes isolated math
primitives, a handle-based scene hierarchy with serial lifecycle callbacks,
deferred scene replacement, and versioned project/scene JSON. Phase 3's
CPU-only asynchronous static-scene pipeline, memory compatibility layer, and
bounded glTF/GLB importer are implemented. The importer supports static
triangle geometry, node transforms, basic metallic-roughness materials, and
decoded images; it rejects unsupported animation, skinning, morph, and
required-extension features explicitly. See
[`docs/PHASE_2_PLAN.md`](docs/PHASE_2_PLAN.md) for design decisions and the
legacy-core compatibility gate. The main engine namespace is `Wesd`; the
project, targets, executable, and include path remain Wednesday-branded.
Phase 3's asset-pipeline scope is in
[`docs/PHASE_3_PLAN.md`](docs/PHASE_3_PLAN.md); its initial importer scope,
resource-handle lifetime, cancellation model, and CLI output are confirmed.
Implementation decisions and verification coverage are recorded in
[`docs/PHASE_3_IMPLEMENTATION_DESIGN.md`](docs/PHASE_3_IMPLEMENTATION_DESIGN.md).
Phase 4 now includes an opt-in DiligentCore/GLFW renderer, a bounded
windowed clear-frame smoke, and an imported static-scene path that prepares
transformed mesh instances and draws them with a shared unlit vertex-color
pipeline. The mesh path is covered by headless preparation tests, and the
three-frame D3D12 and Vulkan asset-render smokes pass locally. Textures, PBR
lighting, and alpha modes are deferred. The architecture and current
implementation slice are documented in
[`docs/PHASE_4_PLAN.md`](docs/PHASE_4_PLAN.md) and
[`docs/PHASE_4_IMPLEMENTATION_DESIGN.md`](docs/PHASE_4_IMPLEMENTATION_DESIGN.md).
Opt-in backend-labelled GPU tests exercise imported textured-scene drawing,
instancing, resize, and sandbox startup; all four D3D12/Vulkan integrations
pass locally in both Debug and Release. The optional renderer also builds in
both configurations. Pixel-level output verification remains open in
[`docs/PHASE_5_PLAN.md`](docs/PHASE_5_PLAN.md). Phase 5
prioritizes material and resource contracts, batching/instancing,
lighting/shadows, and a need-driven render graph before physics and audio
integration.
The renderer sandbox routes GLFW key, mouse, scroll, and focus events through
an engine-owned `InputBus`; its typed event queue is thread-safe to post and
dispatched on the owner thread. Run
`.\build\Debug\wednesday.exe test --suite input --workers 1` for the focused
input tests.

The project uses CMake and CTest for the headless core and CLI. CMake was
selected after both CMake/CTest and xmake passed disposable Windows x64
probes; CMake provides the simplest path to configure, build, and invoke the
same CLI tests from local development and CI. The legacy xmake project is not
copied.

Configure, build, and test with:

```powershell
git submodule update --init --recursive
cmake -S . -B build -A x64
cmake --build build --config Debug --parallel
ctest --test-dir build -C Debug --output-on-failure
.\build\Debug\wednesday.exe --help
.\build\Debug\wednesday.exe test --suite scheduler --workers 1
.\build\Debug\wednesday.exe test --suite memory --workers 1
.\build\Debug\wednesday.exe test --suite assets --workers 1
.\build\Debug\wednesday.exe test --suite importer --workers 1
.\build\Debug\wednesday.exe test --suite input --workers 1
.\build\Debug\wednesday.exe import .\tests\fixtures\static_triangle.glb --workers 1
.\build\Debug\wednesday.exe validate .\tests\fixtures\minimal.wproj.json
.\build\Debug\wednesday.exe inspect .\tests\fixtures\minimal.wscene.json
```

In Visual Studio generators, use `--config Release` to build or test Release.
To build the optional Diligent renderer on Windows, configure with
`-DWEDNESDAY_BUILD_RENDERER=ON`, then run
`.\build\Debug\wednesday.exe render --backend d3d12 --frames 3`. Use
`--backend vulkan` to explicitly select Vulkan. Add
`tests\fixtures\static_triangle.gltf` before the backend option to exercise
asset import and mesh drawing, for example
`wednesday.exe render .\tests\fixtures\static_triangle.gltf --backend d3d12 --frames 3 --workers 1`.
To exercise resize in a bounded run, add
`--resize-after 2 --resize-to 900x600` and request more than two frames.
These windowed smokes require a compatible graphics driver and display;
ordinary tests do not.

Opt-in backend integration tests are registered separately from the default
headless CTest suite:

```powershell
cmake -S . -B build-render -A x64 `
  -DWEDNESDAY_BUILD_RENDERER=ON `
  -DWEDNESDAY_ENABLE_GRAPHICS_TESTS=ON
cmake --build build-render --config Debug --parallel
ctest --test-dir build-render -C Debug -L graphics --output-on-failure
```

An unavailable display/backend is reported as a CTest skip (exit code 77);
renderer, asset, or resize failures remain test failures.

The optional `wednesday_renderer_sandbox` client exercises a continuously
running scene instead of a fixed-frame smoke:

```powershell
cmake --build build-render --config Debug --target wednesday_renderer_sandbox
.\build-render\Debug\wednesday_renderer_sandbox.exe `
  .\tests\fixtures\static_triangle.gltf --backend d3d12 --workers auto
```

Use the arrow keys to orbit, `-`/`=` to zoom, and Escape or the window close
button to exit. Add `--frames 30` for a bounded startup run; the labelled GPU
CTest suite exercises that client path for each configured backend.
The sandbox is an early Phase 5 workload, not completion of the renderer
roadmap. It now samples glTF base-color factors and sRGB textures, uses
imported sampler filtering/address modes, supports alpha masking, and submits
repeated references to one primitive as an instanced draw. Alpha blending,
metallic-roughness lighting, merging distinct meshes by material,
lighting/shadows, and need-driven render-graph evaluation remain future work.
The optional renderer and sandbox build in Debug and Release. Headless CTest
passes 10/10 and all four bounded GPU integrations pass on D3D12 and Vulkan in
both configurations. These tests do not yet assert pixel-level material
output; metallic-roughness lighting and alpha blending remain unsupported.
The versioned JSON serializers use `nlohmann/json` 3.11.3, fetched and
SHA-256-pinned by CMake. New project and scene files use `.wproj.json` and
`.wscene.json`; legacy `.wproj` and `.scene.json` files are not implicitly
loaded. `SceneHost::stop()` explicitly exits the active scene; lifecycle
callbacks are owner-thread-only and serial.

The memory facade in `wednesday/core/os/Memory.hpp` keeps legacy allocation
names and byte-count semantics for `TypedAllocator`; it is not a standard
allocator. New engine code should prefer RAII and standard containers. The
asset pipeline borrows a live `WorkerPool`, bounds accepted jobs, shares
same-key imports through consumer leases, and only publishes completed CPU
data when `pump_completions()` is called on its owner thread. Importers must
cooperate with cancellation and return complete CPU data without touching
scene or renderer state.

No GitHub remote has been added yet.

`EngineContext` owns the logger and worker pool, while the supplied log
stream must outlive the context. Shutdown drains accepted work and can be
called repeatedly from the owner thread; the pool rejects later submissions.
The queue capacity limits pending work, and task exceptions are logged and
also rethrown when reading the submitted future.

See [`docs/PHASE_1_PLAN.md`](docs/PHASE_1_PLAN.md) for the completed first
phase plan. Legacy reference notes and sample fixtures currently remain
outside this repository in the parent `WednesdayRewritten` directory.
