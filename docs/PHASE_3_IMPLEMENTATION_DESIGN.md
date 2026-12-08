# Phase 3 implementation slice design

## Legacy-compatible allocator

### Public API and dependencies

- Add a source-compatible `Wesd::Memory` facade in
  `wednesday/core/os/Memory.hpp`, preserving `alloc_static`,
  `realloc_static`, `free_static`, usage/max-usage/available queries,
  `DefaultAllocator`, and the legacy allocation macros.
- Preserve `TypedAllocator<T>` names and methods. Keep its existing byte-count
  behavior so legacy template call sites do not silently change allocation
  sizes; document that it is not a standard-library allocator.
- Retain the legacy `_GlobalNil` sentinel API and placement-new overloads.
  `memnew_allocator` uses a typed helper so constructor failure calls that
  allocator's matching `free`; callers using the raw function-pointer
  placement-new overload remain responsible for allocator-specific cleanup.
- Provide `AtomicNumber<T>`/`AtomicFlag` compatibility wrappers backed by
  `std::atomic`, and minimal legacy typedef/macro aliases required by these
  headers. Expose both Wednesday include paths and the old `core/...` include
  paths through the target include directories.
- Keep allocation internals private and independent of legacy globals,
  profiling, PCH, editor, and logging systems.

### Allocation and lifetime rules

- Prefix each returned block with private metadata containing the raw
  allocation, requested byte count, requested alignment, and a validation
  marker. Freeing does not depend on the caller repeating the original
  alignment flag.
- `alloc_static` returns null for zero-size and allocation/overflow failure.
  `realloc_static` allocates/copies first; on failure it returns null and
  leaves the original allocation and accounting unchanged. A zero-size
  reallocation frees and returns null.
- Count requested live bytes, update the high-water mark atomically, and make
  the same accounting behavior available in Debug and Release.
- Support the legacy 16-byte aligned request and ordinary `max_align_t`
  alignment. Array helpers add their own alignment padding and metadata so the
  allocation header is never overwritten.
- Construction failure destroys already-built array elements and frees the
  original block. Array deletion destroys elements in reverse order.
- Preserve old allocation macro spelling; new code should prefer RAII and
  standard containers unless legacy compatibility is required.
- Keep allocation accounting active in Release as well as Debug, rather than
  preserving the old build-dependent zero reporting behavior.

### Verification

Test byte accounting, zero-size behavior, overflow/failure-safe realloc,
retained old contents after failed realloc, requested alignment, typed
allocation bounds, array construction/destruction and exception cleanup, and
cross-thread allocation/free. Build and run the focused suite in Debug and
Release before adopting any legacy template headers.

## Async asset-pipeline core

### Public API and dependencies

- Add CPU-only `StaticSceneAsset` data types, `AssetKey`, typed
  `AssetHandle<StaticSceneAsset>`, observable request states/errors, and an
  injectable importer interface.
- `AssetPipeline` borrows the existing `WorkerPool` and a shared importer,
  records its owner thread, and offers `request`, `pump_completions`, and
  `shutdown`. Do not add a process-global manager or renderer dependency.
- The production static-scene importer uses TinyGLTF 2.8.10 and stb_image
  from DiligentTools revision
  `e628e1ac5e9c1d7315d4e983e52cdcd098e7fd4c`. The top-level DiligentEngine
  checkout is registered as a pinned submodule; recursive initialization
  obtains DiligentTools and its exact parser/decoder submodule revisions.
- Parse `.gltf` and `.glb` into owned CPU scene data. Keep GPU resources,
  `Node*`, and Diligent types out of the pipeline and importer.

### Ownership and concurrency

- Canonicalize paths and include asset kind/options in the deduplication key.
- Each request has a consumer lease. Repeated requests share one in-flight
  state/job but have independent cancellation leases; copying one handle
  shares that consumer lease.
- Worker jobs receive owned data, return a complete immutable CPU asset or
  an explicit error, and enqueue a completion. They never touch `AssetPipeline`,
  world nodes, cache maps, or backend APIs.
- Only owner-thread `pump_completions` publishes Ready/Failed/Cancelled state.
  Handles expose only immutable ready data and explicit pending/failure state.
- Bound accepted in-flight requests. Cancellation is cooperative after the
  final live consumer releases its lease; it suppresses publication and does
  not forcibly terminate a worker.
- Pipeline shutdown rejects new requests, cancels remaining work, waits for all
  accepted tasks while the `WorkerPool` remains alive, and releases staged
  results before destruction.
- The initial core validates hierarchy references, transforms, vertex/index
  bounds, material values, and decoded image byte counts before publication.
- Import reads are bounded to 256 MiB per source file and 512 MiB aggregate
  source data; decoded images are bounded to 256 MiB each, 512 MiB aggregate,
  and 16384 pixels per dimension. Cancellation is checked between reads,
  image decodes, and long accessor walks.

### Verification

Use an injected blocking/counting importer to test same-key deduplication,
key separation, queued/loading/publication states, owner-thread publication,
per-consumer cancellation, queue-full/stopped failures, importer exceptions,
and shutdown with work queued/running/completed. Run one-worker deterministic
tests and bounded multi-worker repeats in Debug and Release.

The real importer suite covers embedded `.gltf`, `.glb`, external binary
buffers, malformed accessor ranges, unsupported required extensions, and
unsupported formats. The `wednesday import` CLI reports source/object/image
counts and warnings and returns a nonzero diagnostic for import failures.
