# Wednesday

Wednesday is a new game engine project, informed by the earlier Wednesday
engine but not intended to preserve its C++ API or run Carnage unchanged.

The initial milestone is a portable, headless core with a command-line test
runner and a bounded worker pool. Windows x64 is the first target platform;
platform-specific code will be isolated behind interfaces.

## Status

Phases 1 and 2 are complete. The headless core includes isolated math
primitives, a handle-based scene hierarchy with serial lifecycle callbacks,
deferred scene replacement, and versioned project/scene JSON. Phase 3 is in
progress: the new engine now has a CPU-only asynchronous static-scene asset
pipeline core, an injectable importer boundary, and a legacy-facing memory
compatibility layer. No production glTF importer or renderer upload path is
included yet. See
[`docs/PHASE_2_PLAN.md`](docs/PHASE_2_PLAN.md) for design decisions and the
legacy-core compatibility gate. The main engine namespace is `Wesd`; the
project, targets, executable, and include path remain Wednesday-branded.
Phase 3's asset-pipeline scope is in
[`docs/PHASE_3_PLAN.md`](docs/PHASE_3_PLAN.md); its initial importer scope,
resource-handle lifetime, cancellation model, and CLI output are confirmed.
Implementation decisions and verification coverage are recorded in
[`docs/PHASE_3_IMPLEMENTATION_DESIGN.md`](docs/PHASE_3_IMPLEMENTATION_DESIGN.md).
The proposed DiligentCore-based rendering vertical slice is documented in
[`docs/PHASE_4_PLAN.md`](docs/PHASE_4_PLAN.md). Phase 4 is planning only; the
DiligentEngine checkout under `vendor/` has not yet been registered as a
reproducibly pinned project dependency.

The project uses CMake and CTest for the headless core and CLI. CMake was
selected after both CMake/CTest and xmake passed disposable Windows x64
probes; CMake provides the simplest path to configure, build, and invoke the
same CLI tests from local development and CI. The legacy xmake project is not
copied.

Configure, build, and test with:

```powershell
cmake -S . -B build -A x64
cmake --build build --config Debug --parallel
ctest --test-dir build -C Debug --output-on-failure
.\build\Debug\wednesday.exe --help
.\build\Debug\wednesday.exe test --suite scheduler --workers 1
.\build\Debug\wednesday.exe test --suite memory --workers 1
.\build\Debug\wednesday.exe test --suite assets --workers 1
.\build\Debug\wednesday.exe validate .\tests\fixtures\minimal.wproj.json
.\build\Debug\wednesday.exe inspect .\tests\fixtures\minimal.wscene.json
```

In Visual Studio generators, use `--config Release` to build or test Release.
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
