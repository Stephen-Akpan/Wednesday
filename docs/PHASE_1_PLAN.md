# Phase 1 — Headless Core, CLI, and Test Harness

## Goal

Deliver a buildable C++ core with explicit ownership, a bounded worker pool,
and a headless CLI test command. Keep this phase independent of windows,
graphics, audio, scenes, assets, editor, game scripting, and Carnage import.

## Boundaries

- The core and CLI must build from `WednesdayRewritten\Wednesday` on the
  current Windows x64 toolchain, including this workspace path containing
  spaces.
- Keep platform-specific code behind `platform/` interfaces. Phase 1 should
  not need a platform backend.
- Use standard allocation and standard containers initially. Import legacy
  math only after checking dependencies and adding tests; defer the custom
  allocator and legacy containers pending profiling and focused review.
- No engine subsystem may require a global singleton.
- Do not add a dependency just to avoid writing a small, well-tested core
  facility. Pin and document any third-party dependency that is selected.

## Work sequence

### 1. Build-system probe and project skeleton

Run a small, disposable build/test spike using the viable candidates (xmake
and CMake/CTest). Evaluate:

- clean configure/build from the actual nested repository path;
- supported Windows x64 compiler configuration and portable target setup;
- test discovery and non-zero status when zero tests are registered;
- easy CLI invocation for local use and CI;
- dependency acquisition and CI setup complexity.

**Decision:** use CMake/CTest. Both CMake/CTest and xmake passed disposable
Windows x64 probes from the nested path; CMake is selected for its direct
CTest integration and straightforward CI/local parity without extra
dependencies. The real project configuration is in `CMakeLists.txt`. Do not
copy the old project files or rely on its PCH. Validate Debug and Release.

### 2. Core library and lifecycle

- Define the smallest public namespace, export/include layout, error/result
  convention, and startup/shutdown ownership.
- Build `wednesday_core` without windowing, GPU, audio, or scripting
  dependencies.
- Add structured logging with explicit initialization and teardown. Logs must
  reach console output; file output can be optional.
- Keep exception/error reporting explicit at subsystem boundaries. Avoid
  silent fallback behavior.
- Establish warning levels and formatting rules in the build from the first
  target.

### 3. CLI and test runner

Add a headless `wednesday` executable with these initial commands:

```text
wednesday --help
wednesday --version
wednesday test
wednesday test --suite core
wednesday test --suite scheduler --workers 1
```

Requirements:

- Return a non-zero status for invalid arguments, test failures, and zero
  discovered tests.
- Print concise, actionable failures; support a machine-readable output mode
  only if it can be kept stable and tested.
- Do not depend on the caller's working directory for locating the executable
  or tests.
- Keep tests registered in the selected build/test system and runnable from
  the CLI; do not make a “nothing to test” result successful.
- Keep output deterministic where practical and isolate temporary files.

### 4. Worker pool

Build a small scheduler only after the core/error and test interfaces exist.
Keep the first API narrow; do not add work stealing, priorities, task graphs,
or a Jolt adapter without measured or concrete requirements.

Initial contract:

- Explicit construction with a configurable worker count and bounded pending
  queue.
- Submission reports `queue full` or `stopped` immediately; it must not block
  a worker while waiting for capacity.
- Tasks own their captured data. No worker may mutate scene state, call
  platform/GPU APIs, or outlive scheduler shutdown.
- Task exceptions are observed and reported; task completion/error is
  inspectable by the submitter or logger.
- Graceful shutdown drains accepted work and joins every worker. If a
  cancel-pending mode is implemented, its semantics must be explicit and
  tested.
- A one-worker configuration is supported for serialized, reproducible tests.
- Record effective worker count and basic submitted/completed/failed counts.
  Defer high-overhead tracing until there is a consumer for it.

Do not include arbitrary engine callbacks in worker jobs during this phase.
The pool's purpose is to establish safe infrastructure and testable contracts,
not to claim a performance improvement before workloads exist.

### 5. CI and developer commands

After the build system is selected, add a minimal CI workflow for Windows x64:
configure, build, and run the registered headless tests. A future Linux job
can validate portability after the first milestone. CI must fail on build
errors, failing tests, and an empty test registry.

Document exact configure/build/test commands in this README after validating
them locally. Keep outputs under ignored build directories.

## Focused acceptance tests

### CLI/build

- Configure/build succeeds from the repository directory, despite spaces in
  the full path.
- `--help` and `--version` exit successfully.
- Invalid command/argument and zero-test discovery exit non-zero.
- Test failures propagate to the process exit code.
- The same test command works when launched from a different current working
  directory.

### Worker pool

- Construct/shutdown with one and multiple workers.
- Execute no-op, value-producing, and exception-throwing tasks.
- Verify accepted work completes before graceful shutdown returns.
- Reject submissions after shutdown and when the bounded queue is full.
- Verify task errors are visible and do not terminate unrelated workers.
- Stress repeated create/submit/drain/destroy cycles with a timeout.
- Run the lifecycle suite at worker counts 1, 2, and a small configurable
  higher count. Use deterministic inputs and report the seed on stress failure.

### Core lifecycle

- Startup failure returns an error and does not leave partially initialized
  systems running.
- Shutdown is idempotent or explicitly rejects repeated calls; select and
  test one contract.
- No worker remains alive after engine shutdown.

## Exit criteria

- The repository builds cleanly in Debug and Release from its nested path.
- The test runner discovers at least one test and has a non-zero failure path.
- Core lifecycle and worker-pool acceptance tests pass repeatedly.
- CI exercises the same headless tests developers run locally.
- No graphics, audio, project/scene, editor, or scripting dependencies have
  leaked into the headless target.

## Decisions deliberately deferred

- Public game/scene/component API and serialization format.
- Scripting language/runtime, including whether to reuse Zyla.
- Windowing/input backend and graphics/audio backends.
- Physics integration and how its worker budget relates to the engine pool.
- Custom allocator adoption, custom container adoption, and math API freeze.
- Repository license and public release policy.
