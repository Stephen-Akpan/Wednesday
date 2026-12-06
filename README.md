# Wednesday

Wednesday is a new game engine project, informed by the earlier Wednesday
engine but not intended to preserve its C++ API or run Carnage unchanged.

The initial milestone is a portable, headless core with a command-line test
runner and a bounded worker pool. Windows x64 is the first target platform;
platform-specific code will be isolated behind interfaces.

## Status

Phase 1 is complete. Phase 2 planning and implementation are underway; the
first slice adds isolated math primitives and a handle-based world hierarchy.
See [`docs/PHASE_2_PLAN.md`](docs/PHASE_2_PLAN.md). The main engine namespace
is `Wesd`; the project, targets, executable, and include path remain Wednesday-
branded.

The project uses CMake and CTest for the headless core and CLI. CMake was
selected after both CMake/CTest and xmake passed disposable Windows x64
probes; CMake provides the simplest dependency-free path to configure, build,
and invoke the same CLI tests from local development and CI. The legacy xmake
project is not copied.

Configure, build, and test with:

```powershell
cmake -S . -B build -A x64
cmake --build build --config Debug --parallel
ctest --test-dir build -C Debug --output-on-failure
.\build\Debug\wednesday.exe --help
.\build\Debug\wednesday.exe test --suite scheduler --workers 1
```

In Visual Studio generators, use `--config Release` to build or test Release.
No GitHub remote has been added yet.

`EngineContext` owns the logger and worker pool, while the supplied log
stream must outlive the context. Shutdown drains accepted work and can be
called repeatedly from the owner thread; the pool rejects later submissions.
The queue capacity limits pending work, and task exceptions are logged and
also rethrown when reading the submitted future.

See [`docs/PHASE_1_PLAN.md`](docs/PHASE_1_PLAN.md) for the completed first
phase plan. Legacy reference notes and sample fixtures currently remain
outside this repository in the parent `WednesdayRewritten` directory.
