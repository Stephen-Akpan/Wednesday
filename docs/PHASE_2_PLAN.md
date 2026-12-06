# Phase 2 — World, Lifecycle, Math, and Serialization

## Goal

Add a headless, deterministic scene/world model on top of the Phase 1 core.
Define safe node ownership and handles, hierarchical transforms, ordered
lifecycle traversal, deferred structural changes, and versioned project/scene
files. Bring in selected legacy math only after making it compile and behave
independently of legacy engine infrastructure.

## Confirmed direction and current state

- **World model:** hierarchy-first scene graph, confirmed by the user. Do not
  introduce a full ECS in this phase.
- **Math scalar:** fixed `float`, confirmed by the user. Do not make precision
  a build-time switch or serialize transforms using platform-dependent types.
- Keep lifecycle callbacks serial and on the world-owning thread. The worker
  pool may process independent immutable data, but jobs must not mutate the
  live world or retain node pointers.
- The engine's public root namespace is `Wesd`; library targets, executable
  names, and include-directory layout remain `Wednesday`-branded.
- Carnage and the old scene format remain read-only behavioral references.
  Import/migration is not part of this phase.
- Phase 1 uses standard C++ containers and contains no legacy math or template
  library code. Phase 2 has started a dependency-isolated adaptation of the
  legacy `Vector2`/`Vector3` foundations and a handle-based world skeleton.

## Phase boundaries

In scope:

- A `World`/scene graph with an owned root, parent-child relationships, and
  validated runtime handles.
- Local and global transform behavior across the complete ancestor chain.
- Deterministic enter, update, and exit traversal, with queued structural
  changes applied at documented safe points.
- A headless active-scene owner that defers scene replacement until traversal
  has returned.
- New, versioned project-manifest and scene serialization, validation, and a
  small fixture project.
- A focused, dependency-isolated math module needed by transforms.
- CLI/test coverage and Windows x64 CI for the new world and file formats.

Out of scope:

- Graphics, audio, physics backend, asset loading, editor, gameplay scripting,
  networking, and old-format import.
- Parallel scene callbacks, concurrent mutation of a live world, ECS storage,
  wholesale allocator/container replacement before its compatibility gate, and
  performance claims without a measured workload.

## Design proposals to settle before implementation

### Ownership, identity, and mutation

- `World` owns nodes. Callers hold a `NodeHandle` containing a world id, slot,
  and generation, not an owning pointer. Validate all three on lookup;
  destroying a node invalidates its handles. This is implemented in the
  initial world slice.
- Keep runtime handles distinct from persistent IDs in files. Never serialize
  slot indices or memory addresses.
- Keep tree edits under `World` control. Child insertion and subtree removal
  requested during traversal are queued until the traversal finishes. Reject
  stale handles and additions under a pending removal.
- `World` and `Node` access is confined to the thread that created them;
  cross-thread lookups and node access fail explicitly. The initial visitor
  traversals are serial and do not expose mutable child storage.
- Subtree removal invalidates all descendant handles when the queued mutation
  commits. Reparenting is not exposed yet; settle local-versus-global
  transform preservation before adding it.
- Names are labels, not identity. Duplicate-name lookup behavior must be
  explicit and deterministic.

### Lifecycle and update order

- Preserve the useful old-engine ordering: enter parent before children;
  update parent before children; exit children before parent.
- Traverse a stable view for each callback pass. Mutations requested by a
  callback must not invalidate the active traversal.
- Apply queued edits after the current pass, then process deferred active-scene
  replacement only after all callbacks on the old scene have returned.
- Keep callbacks serial in this phase. Define which thread owns a `World` and
  how misuse is detected. Do not let worker jobs retain raw node pointers.
- Decide whether Phase 2 introduces both variable-step update and a fixed-step
  hook, or only defines the lifecycle contract that physics will later use.
  Do not simulate physics in this phase.

### Transform semantics

- A node's global transform composes through every transform-bearing ancestor,
  not just an immediate parent. Specify the behavior of non-transform parent
  nodes and the composition convention.
- The initial world slice composes translation through every ancestor.
  Rotation, scale, and a full affine transform are still pending.
- Test parent-child-grandchild translation, rotation, scale, reparenting,
  inverse transforms, and degenerate/non-finite inputs.
- Keep cached global transforms out of the first implementation unless
  profiling shows recomputation is a real cost; if caching is introduced,
  define invalidation on edits and reparenting.

### Project and scene serialization

- Define separate, versioned roots for a project manifest and a scene document.
  Include a schema version from the first file; do not use text-search parsing.
- Persist an allowlisted node type and its typed data, hierarchy order, and
  persistent IDs. Resolve references by persistent ID, never runtime handle.
- Validate duplicate IDs, unknown types, malformed transforms, invalid
  hierarchy, unsupported versions, and missing files with path-aware errors.
- Define required fields, version-specific defaults, unknown-field handling,
  and whether save output is canonical. Preserve child order and make output
  deterministic where practical.
- Evaluate a small, maintained JSON library and its licensing, pinning, and
  CI acquisition behavior before adding it. Do not hand-roll a parser without
  a clear, tested reason.
- Do not silently interpret legacy `.wproj`/`.scene.json` files as the new
  format. Keep the legacy fixture set outside normal acceptance tests.

## Legacy math and template reuse work

The old math headers are not drop-in dependencies: `MathDefs.hpp` depends on
legacy typedefs and macros; vector operations include legacy math helpers;
`Quaternion` depends on the legacy string type; and `Transform3D` includes
legacy plane/basis and `Vector<T>`. The old default `real_t` is float, but a
build define can change it to double. The new engine has fixed `Real` to float;
legacy macros and build-time precision switches must not leak into public
headers.

Recommended first math scope:

- Audit and selectively port/adapt `Vector2`, `Vector3`, `Vector4`,
  `Quaternion`, `Basis`, and `Transform2D`/`Transform3D` into a
  `Wesd::math` module. Add additional types such as planes, integer
  vectors, colors, projections, and random helpers only when a Phase 2
  consumer needs them.
- Replace legacy typedefs, macros, assertions, and string conversion
  dependencies with a narrow, standard-C++ interface. Preserve source
  provenance and any applicable notices. Do not copy entire dependency
  families merely to make one transform header compile.
- Use fixed `float` precision. This matches the legacy default and is now
  confirmed for the new math API. Keep serialized transforms explicitly
  numeric and versioned; do not make binary layout part of the file format.
- Add numerical tests for boundary cases and operations used by hierarchy
  composition. Treat legacy output as comparison evidence, not proof of
  correctness.

Template-type assessment:

- **Do not import `Vector<T>` or `SharedData<T>` unchanged.** They depend on
  the legacy allocator, custom memory API, error macros, and atomics, and the
  copy-on-write semantics need dedicated correctness and thread-safety tests.
- **Do not import `HashMap`/`HashSet` unchanged.** They use legacy allocation,
  assertions, and hash infrastructure. Prefer standard containers until a
  measured requirement justifies another implementation.
- Simple utilities such as `Pair` are easy to isolate but duplicate standard
  library facilities; only adopt one when the world API has a concrete need
  and its semantics are better than the standard alternative.
- Use `std::vector` for ordered children and Phase 1 standard containers for
  internal storage initially. Runtime handles should be a new generation-
  checked type, not a direct reuse of the legacy `RID`.

The initial Phase 2 implementation combines a small compile-and-test math
spike with an explicit template reuse decision, not a bulk copy of the old
`core` directories. The `Vector2`/`Vector3` adaptation is under
`include/wednesday/math/`; it intentionally omits the old engine's macros,
string conversions, and custom allocator dependencies. A hierarchy/handle
slice now lives under `include/wednesday/scene/World.hpp`; it deliberately
uses standard ownership and containers while the old allocator/template
integration is evaluated.

The user reports that the legacy atomics, allocator, template types, string,
and spdlog integration were fully tested in their original engine. That
history makes them stronger reuse candidates, but integration into this
independent C++20 core still needs a focused compatibility gate. Schedule that
gate early in Phase 2, before freezing `World` storage and resource ownership:

1. Build the legacy atomic/allocator subset in an isolated target with no PCH
   or unrelated engine globals, preserving its original provenance.
2. Verify the actual new-engine usage paths: aligned and array allocation,
   construction/destruction, realloc and allocation failure semantics,
   cross-thread allocation/free, atomic reference counts, and Debug/Release
   behavior on the current Windows toolchain.
3. Then evaluate `Vector<T>`, `HashMap`, `HashSet`, and `String` against their
   existing legacy tests plus small Wednesday-facing tests. Import only the
   dependencies required by accepted types; do not make standard-library
   allocation global or silently change container semantics.
4. Evaluate spdlog's provenance/license, pinning and acquisition model, and
   thread-safe sink behavior. If adopted, keep the current injected logger
   facade and avoid a process-global engine logger.
5. If the gates pass, migrate the owning engine subsystems before expanding
   their public APIs. Otherwise retain standard containers and define a
   narrow adapter or defer the component.

In practical terms, the allocator/atomic review belongs now, during early
Phase 2; adoption should happen before world and resource storage APIs harden,
not as a late cleanup. The template/string migration can follow once the
allocator decision is evidenced and each type has a bounded dependency set.

## Work sequence

1. **Design and reuse gate:** fixed `float` and hierarchy-first are confirmed.
   Settle persistent-ID shape, reparent semantics, file schema versioning,
   and JSON dependency. Record ownership, serialization impact, and
   verification before adding those APIs.
2. **Math spike:** the initial `Vector2`/`Vector3` foundation is implemented
   under `Wesd::math` and tested independently of the legacy tree. Extend it
   only with operations required by hierarchy and serialization.
3. **World and hierarchy:** the initial `World`/`Node` hierarchy, world-scoped
   generation-checked handles, safe-point add/remove, owner-thread checks,
   serial traversal, and ancestor-composed translation are implemented.
   Reparenting and rotation/scale remain subsequent work.
4. **Lifecycle and deferred edits:** implement stable traversal, lifecycle
   ordering, safe-point edit application, and deferred scene replacement.
   Verify callback-driven add/remove/reparent and scene replacement.
5. **Versioned persistence:** implement project/scene encoding, decoding, and
   validation, then add a small fixture and round-trip tests. Do not add a
   legacy importer.
6. **CLI and CI:** add headless commands for validating/inspecting a new
   project or scene, register all tests, and exercise the same checks in
   Windows x64 Debug and Release.

## Acceptance tests and exit gate

- A stale handle fails after destruction and cannot resolve a recycled slot;
  adding a child beneath a descendant is rejected without corrupting the tree.
- Parent/child/grandchild transforms compose correctly through all ancestors;
  non-transform nodes do not unexpectedly sever inheritance.
- Enter/update ordering is parent-first and exit ordering is child-first.
  Callback-requested mutations do not invalidate traversal, and a requested
  scene switch cannot destroy the active callback stack.
- Identical inputs produce the same traversal order and canonical saved scene.
- Valid project/scene fixtures decode and round-trip. Invalid JSON, unsupported
  schema versions, duplicate persistent IDs, unknown node types, malformed
  transforms, and invalid hierarchies produce explicit non-zero CLI results.
- Tests run headlessly without graphics, audio, scripting, or external legacy
  build outputs. Debug and Release CMake/CTest checks pass on Windows x64.
- The legacy math subset builds without legacy engine headers or runtime
  dependencies; selected template utilities have a documented keep/adapt/
  replace decision and focused tests.

## Decisions intentionally deferred

- Whether the new runtime eventually needs scripting, and which runtime to use.
- Physics, rendering, audio, and asset APIs and their thread-affinity contracts.
- ECS/component storage, parallel callbacks, custom allocator adoption, and
  broad legacy template reuse.
- Import/migration of existing projects and scenes.
