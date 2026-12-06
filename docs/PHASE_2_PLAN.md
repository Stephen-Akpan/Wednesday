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
- Carnage and the old scene format remain read-only behavioral references.
  Import/migration is not part of this phase.
- Phase 1 uses standard C++ containers and contains no legacy math or template
  library code. Phase 2 has started a dependency-isolated adaptation of the
  legacy `Vector2`/`Vector3` foundations.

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
  allocator/container replacement, and performance claims without a measured
  workload.

## Design proposals to settle before implementation

### Ownership, identity, and mutation

- `World` owns nodes. Callers hold a small `NodeHandle` containing a slot and
  generation, not an owning pointer. Validate the generation on every lookup;
  destroying a node invalidates its handles.
- Keep runtime handles distinct from persistent IDs in files. Never serialize
  slot indices or memory addresses.
- Keep tree edits under `World` control. Add, remove, and reparent requests
  made during traversal are queued and committed at defined safe points.
  Reject parent cycles and stale handles explicitly.
- Specify removal behavior for subtrees, handle invalidation timing, ordering
  of queued conflicting edits, and whether reparenting preserves local or
  global transform before exposing these operations publicly.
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
build define can change it to double. These conventions need an explicit new
engine decision rather than leaking old macros into public headers.

Recommended first math scope:

- Audit and selectively port/adapt `Vector2`, `Vector3`, `Vector4`,
  `Quaternion`, `Basis`, and `Transform2D`/`Transform3D` into a
  `wednesday::math` module. Add additional types such as planes, integer
  vectors, colors, projections, and random helpers only when a Phase 2
  consumer needs them.
- Replace `Wesd`-specific typedefs, macros, assertions, and string conversion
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

The first implementation work is a small compile-and-test math spike and an
explicit template reuse decision, not a bulk copy of the old `core`
directories. The initial `Vector2`/`Vector3` adaptation is under
`include/wednesday/math/`; it intentionally omits the old engine's macros,
string conversions, and custom allocator dependencies.

## Work sequence

1. **Design and reuse gate:** settle scalar precision, handle/persistent-ID
   shape, callback ownership, safe points, reparent semantics, file schema
   versioning, and JSON dependency. Record the public API, ownership,
   serialization impact, and verification plan before adding headers.
2. **Math spike:** add only the selected types and their direct implementation
   dependencies under the Wednesday namespace. Compile them independently of
   the legacy tree; add focused numerical tests. Keep standard containers.
3. **World and hierarchy:** implement ownership, handles, hierarchy, validated
   edits, and transform composition. Add invalid-handle, cycle, and
   multi-level-transform tests.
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
