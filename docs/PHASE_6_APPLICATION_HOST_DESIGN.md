# Phase 6 Application Host Design

## Public API and dependencies

- Add `ProjectContext`, which exposes the engine-owned `EngineContext` to a
  client project factory.
- Add `ApplicationHost`, which owns `EngineContext`, creates a client project
  through a factory, runs its variable-step lifecycle, and returns a process
  status.
- Keep the host dependency-isolated from Diligent, GLFW, renderer options, and
  window APIs. Renderer/window integration is a later Phase 6 slice.
- Keep `Project` as the client-facing lifecycle boundary.

## Ownership and lifetime

- `ApplicationHost` owns the engine context and the project instance.
- The project factory receives a reference to the host-owned context.
- The host finalizes the project and shuts down the engine on every exit path,
  including exceptions and bounded-frame completion.
- The host owns the loop timing. It supplies a finite, non-negative frame delta
  to `Project::process`.
- A zero frame limit means unbounded execution; a positive limit is intended
  for tests and diagnostic clients.

## Serialization impact

No project or scene schema changes. The host's frame limit and engine
configuration are transient runtime options.

## Verification

- Test project creation, initialization, processing, finalization, and quit.
- Test bounded execution and exact frame counts.
- Test exception cleanup so project finalization and engine shutdown still
  occur.
- Build Debug and Release headless targets without graphics dependencies.
