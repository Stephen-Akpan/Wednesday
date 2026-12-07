# Phase 2 lifecycle design

## Public API and dependencies

- Add protected `Node` hooks for enter, variable-step process, and exit.
- Add explicit `World` enter/process/exit operations; callbacks remain serial
  and owner-thread-only, with enter/process parent-first and exit child-first.
- Add a `SceneHost` that owns one world and accepts one deferred replacement
  request at a time. Replacement occurs only after the current lifecycle pass
  and its queued world mutations finish.
- Keep lifecycle code dependent only on the existing scene and math headers.

## Ownership and lifetime

- `World` continues to own all nodes and runtime handles remain world-scoped.
- A node is marked entered only after its enter hook succeeds. Failed entry
  rolls back successfully entered nodes in reverse order.
- Active subtree insertion enters the new subtree at the mutation safe point;
  active subtree removal exits it before invalidating handles.
- Reparenting within the same active world emits no enter/exit hooks.
- `SceneHost` owns the active and pending worlds. It destroys the old world
  only after its exit hooks and all in-flight callbacks have returned.

## Serialization impact

Lifecycle state and runtime world ownership are not serialized. Scene documents
persist node names, local transforms, persistent IDs, and child order; loading
creates a fresh inactive world and lifecycle starts only when explicitly asked.

## Verification

Add focused tests for callback order, variable delta validation, active
subtree insertion/removal, callback-requested mutations, exception-safe entry,
and scene replacement requested during processing. Run the world suite and
full Debug/Release CTest after implementation.
