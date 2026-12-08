# Phase 3 — Assets and asynchronous resource pipeline

## Status

The CPU-only asynchronous asset pipeline and initial static glTF/GLB importer
are implemented. Renderer upload and scene instantiation remain deferred.

## Goal

Build an owner-thread-managed asset pipeline that can read and prepare CPU
asset data on the existing bounded worker pool, deduplicate concurrent
requests, and publish only complete results. Keep this phase headless and
independent of rendering, audio, physics, and gameplay scripts.

## Evidence from the previous engine

- The old `ResourceManager` keeps a path-to-RID cache and resource references,
  but its load path checks the cache, performs the file load outside the lock,
  then registers without a second cache check. Two simultaneous requests can
  therefore decode and publish duplicate resources. The new implementation
  must deduplicate at request creation, before any worker starts.
- Old resources combine CPU data and backend state: `MeshResource` includes
  Diligent buffer interfaces, while `TextureResource` stores CPU pixels and
  Diligent texture/SRV pointers. The new Phase 3 asset representation should
  contain CPU-owned data only; GPU objects belong to a later owner-thread
  renderer boundary.
- `GltfSceneResource` is the strongest legacy asset reference. It parses glTF
  and GLB, reads external and embedded image data, and extracts nodes, meshes,
  materials, textures, skins, and animation data. Its implementation depends
  on legacy `String`, `Vector`, `Ref`, `Resource`, math types, profiling, and
  Diligent-coupled resource classes, so it is behavioral reference rather than
  a drop-in importer.
- The legacy `Asset Import Profile` executable provides useful CLI precedent:
  report source bytes, imported object counts, stage timings, image dimensions,
  and warnings/errors. The new CLI should provide comparable deterministic
  reports, without requiring Tracy or a graphics backend.
- The existing `WorkerPool::try_submit` is bounded and returns either a
  future or immediate `QueueFull`/`Stopped` errors. It has no built-in
  cancellation or task-group API; do not assume jobs can be forcibly stopped.

## Proposed first-format scope

Recommended Phase 3 deliverable:

- Import `.gltf` and `.glb` into immutable CPU-side scene data.
- Support static triangle meshes, node hierarchy/transforms, basic metallic-
  roughness material properties, and embedded/external image bytes plus a
  decoded pixel representation where a pinned decoder is available.
- Validate file/container structure, accessor bounds, indices, finite
  transforms/vertices, image references, and unsupported required extensions.
- Preserve names and source relationships needed by later scene instantiation.
- Defer animation clips, skeleton/skin evaluation, GPU upload, audio import,
  texture streaming, hot reload, and legacy scene/project migration unless
  explicitly added after this first gate.

The glTF parser and image decoder must be selected and pinned by version and
hash or immutable commit, with license/provenance recorded. Before adopting
any parser already used by the legacy tree, inspect its exact vendored source
and notice; do not copy the old importer or its large dependency graph.

## Proposed ownership and async contract

- Construct `ResourcePipeline` explicitly with references to `WorkerPool`,
  injected asset readers/importers, and the owner thread. Avoid a singleton.
- Identify a resource by an `AssetKey` containing the canonical absolute path,
  resource/import type, and import-options or importer-version fingerprint.
  Normalize separators and lexical `.`/`..`; use platform-appropriate
  case-folding on Windows. Do not use the unnormalized user spelling as the
  deduplication key.
- Concurrent requests for the same key share one in-flight job and one
  result state. A type mismatch or incompatible import fingerprint is a
  distinct key, not an unsafe cast of a cached object.
- Represent observable states as `Queued`, `Loading`, `AwaitingPublication`,
  `Ready`, `Failed`, and `Cancelled`. Return a typed request/handle that can
  query state and error; accessing data before `Ready` fails explicitly.
- Worker jobs receive owned paths/options and return a fully built immutable
  CPU result (or a typed error). They must not receive `Node*`, mutate the
  cache, publish resources, or touch a graphics/audio API.
- Workers push completion records to a synchronized completion queue.
  `pump_completions()` runs on the owner thread, validates the request is still
  live, and atomically publishes the complete result. No caller can observe a
  partially decoded object.
- A consumer may cancel its request. Cancellation suppresses publication for
  that request; shared work continues while another consumer still needs it.
  If all consumers cancel, set a cooperative cancellation token checked
  between read/decode/import stages. The worker may finish its current
  non-interruptible operation; the API must not promise forced thread
  termination.
- Bound both queued/in-flight request count and source-file size. A full
  pipeline returns a visible `QueueFull` result rather than blocking the owner
  or a worker. Report decoded memory usage; choose aggregate byte-budget
  enforcement only after measuring representative fixture sizes.
- Resource handles pin the published immutable CPU data. Cache eviction may
  remove only entries not pinned by a live handle; eviction never invalidates
  an existing handle.
- During shutdown, reject new requests, mark uncancellable consumers
  cancelled, drain/join accepted worker tasks while the pool remains alive,
  discard or finish completion records deterministically, then release the
  cache. The pipeline must be destroyed before its referenced worker pool.
- This phase does not attach imported resources to `World` nodes. Scene
  instantiation and scene-owned cancellation are designed alongside the later
  resource-to-render/scene integration, not via worker-held node pointers.

## Error, diagnostics, and CLI contract

- Distinguish invalid path, unsupported format/extension, read failure,
  malformed asset, resource limit, queue full, cancellation, and importer
  failure. Include the canonical source path and import stage in diagnostics.
- Keep diagnostics as plain CPU data: source byte count, object counts,
  decoded byte counts, warnings, and per-stage durations. Timings are reports,
  not performance claims or acceptance thresholds.
- Add `wednesday import <asset-path> [--workers N]` to run a headless import,
  pump completion on the owner thread, and print a stable summary. Errors
  return non-zero and must not emit success-shaped empty resources.
- Keep the unit tests independent from the parser by injecting a small fake
  importer/reader; add real parser fixtures in the importer integration suite.

## Work sequence

1. **Dependency and fixture gate:** inspect parser/decoder provenance, licensing,
   acquisition reproducibility, and fixture sizes. Select glTF/GLB and exact
   supported feature subset before coding.
2. **Asset data model:** define immutable CPU mesh/material/image/scene data,
   typed diagnostics/errors, `AssetKey`, handle lifetime, and state transitions.
3. **Synchronous importer spike:** parse one small fixture, validate malformed
   inputs and unsupported required extensions, and report deterministic counts
   before adding concurrency.
4. **Deduplication and async pipeline:** add request sharing, bounded in-flight
   admission, worker read/decode/import, owner-thread completion publication,
   cancellation semantics, failure reporting, and deterministic shutdown.
5. **CLI and tests:** add `import`, fake-importer unit tests, real fixture
   integration tests, and CLI failure/success checks.
6. **Verification:** run Debug and Release CTest, one-worker deterministic
   tests, and concurrency repeats with 2 and a small multi-worker count.
   Record import timings as diagnostic output only.

## Acceptance gate

- Many simultaneous requests for one canonical key invoke the importer once
  and all live handles observe the same fully ready CPU result.
- Different resource types or import-option fingerprints do not alias.
- No result is observable as `Ready` before owner-thread publication.
- Queue-full, stopped-pool, malformed-input, read, and importer failures are
  explicit and retain actionable source/stage diagnostics.
- Cancelling one consumer does not cancel other live consumers; cancelling
  all consumers suppresses publication and releases staged CPU data.
- Shutdown with queued, running, and completed-but-unpublished jobs terminates
  without deadlock, use-after-free, or worker access to a destroyed pipeline.
- Real static-asset fixtures produce stable object counts and valid bounds,
  indices, transforms, and image dimensions. Fixture checks run headlessly.
- Debug and Release CLI/CTest tests pass; no graphics, audio, physics, or
  scripting dependencies leak into `wednesday_core`.

## Confirmed decisions

- **Format/content:** glTF and GLB; static triangle meshes, node hierarchy,
  basic PBR material properties, and images. Defer skins and animation clips.
- **Lifetime:** shared typed handles pin immutable CPU data; cache eviction
  applies only after the final live handle is released.
- **Cancellation:** cancellation is per consumer. Keep shared work while any
  consumer remains; once all cancel, use cooperative cancellation and suppress
  publication. Do not promise forced thread termination.
- **CLI:** validate/import and print a deterministic report only. Do not create
  a normalized intermediate asset format in the first milestone.

The importer uses TinyGLTF 2.8.10 and stb_image from the pinned DiligentTools
submodule (revision `e628e1ac5e9c1d7315d4e983e52cdcd098e7fd4c`). Their upstream
license/provenance notices remain in the vendor checkout; recursive
submodule initialization restores their exact revisions.

The implementation adds `.gltf` and `.glb` parsing, external and embedded
buffers, image decoding, static triangles, transforms, base-color texture and
factor data, and explicit warnings/errors for unsupported format features.
Source and decoded-image byte/dimension limits are enforced before
publication. The `wednesday import` command and focused parser fixtures provide
the first user-facing and integration-test paths.

## Explicitly deferred

- GPU upload/destruction and render-backend resources.
- Scene instantiation, asset references in serialized nodes, hot reload, and
  project-wide dependency graphs.
- Audio decoding, font import, physics cooking, compressed texture formats,
  and streaming.
- Full legacy `GltfSceneResource` reuse, importer performance thresholds, and
  direct scheduling of arbitrary gameplay callbacks.
