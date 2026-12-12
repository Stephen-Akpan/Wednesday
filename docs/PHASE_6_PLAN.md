# Phase 6 - Game Application and Client Runtime

## Goal

Turn Wednesday from a renderer-focused application into a reusable game
engine/runtime boundary. A client should be able to define a project class,
build an executable or client target, load a project manifest, enter a scene,
receive ordered frame callbacks, request scene changes, and render the active
world without embedding engine internals in the client.

This phase preserves the legacy engine's useful client model:

- the engine owns the process entry point and main loop;
- the client supplies a `Project`/game application;
- the project owns game-specific lifecycle and scene behavior;
- project manifests select the initial scene and application settings;
- scene changes are deferred until the active traversal has returned.

It does not port legacy engine managers or containers wholesale.

## Current implementation status

The first slice is complete: `ApplicationHost` owns the engine context,
constructs a client project through `ProjectContext`, runs the variable-step
project lifecycle, enforces bounded test runs, and guarantees project/engine
cleanup on normal, invalid-factory, factory-error, and project-error exits.
The host remains graphics-independent; renderer/window integration is the next
slice.

## Confirmed direction

- Add an engine-owned application host that constructs and runs a client
  project. The client supplies a factory, not a bespoke main loop.
- Keep `Project` as the public client-facing lifecycle abstraction. Add only
  the methods needed by a real game runtime; do not expose Diligent, GLFW,
  worker-pool, or renderer implementation types.
- Keep `World`/`Node` as the gameplay scene model. The scene host remains the
  owner of active-world lifecycle and deferred replacement.
- Keep asset import and GPU publication owner-thread-only. A project may
  request assets and scene changes, but worker jobs cannot mutate live nodes.
- Preserve the existing one-thread scene/input/render owner contract.
- Keep the initial runtime focused on static scenes and client-defined nodes.
  Do not introduce a full ECS, component reflection, scripting, networking,
  editor, or arbitrary plugin system in this phase.
- Add a minimal built-in node type boundary for scene content that must reach
  the renderer. Keep renderer-specific data behind engine-owned adapters.
- Make project and scene loading deterministic and explicit. Project
  manifests may include title, window dimensions, initial scene, and runtime
  backend selection, but paths remain project-relative.

## Current gaps

The rewritten engine already has the required building blocks, but they are
not composed as a game runtime:

- `TestProject` is defined inside `clients/TestApp/main.cpp`; clients cannot
  provide a project through a stable engine entry contract.
- `Project` only has `initialise`, variable-step `process`, `finalise`, quit,
  and configuration. It has no engine context, scene host, project manifest,
  or scene-transition lifecycle.
- `TestApp` imports a raw `CpuStaticScene` and passes it directly to the
  renderer. That scene is not a live `World`, so client nodes cannot own
  gameplay behavior.
- `SceneHost` supports deferred scene replacement, but no project/runtime
  owns it or loads replacement worlds from project paths.
- The project serializer only records a scene path. It has no client-facing
  runtime configuration or validation contract.
- The renderer API is still tied to a complete CPU static scene snapshot.
  It needs a scene/world adapter or a stable render-frame description before
  game nodes can drive rendering.
- There is no runtime executable that loads a project manifest and invokes a
  client project factory.

## Proposed public architecture

### 1. Engine application host

Add an engine-owned `Application`/`ApplicationHost` that:

- initializes `EngineContext`, input, logging, window/backend, and the
  renderer;
- loads a project manifest and creates the client project;
- invokes `initialise`, `process`, and `finalise`;
- owns the unbounded or bounded main loop;
- handles window close, resize, and quit;
- reports initialization/import/render failures with stable exit codes.

The host does not contain game-specific logic. The client supplies:

```cpp
std::unique_ptr<Wesd::Project> create_project(
    Wesd::ProjectContext& context);
```

The factory is resolved from the client target. A conventional executable
target can define it directly; a reusable client library can export it through
the existing CMake boundary.

### 2. Project lifecycle

Extend `Project` with explicit lifecycle phases:

- `initialise(ProjectContext&)`;
- `process(float delta)`;
- `physics_process(float fixed_delta)` as a no-op/default hook;
- `finalise()`;
- `request_scene_change(path/data)`;
- `request_quit()`.

The first slice should keep variable-step `process` authoritative. Add a
fixed-step scheduler only if the project can opt into it and the scheduling
contract is tested. The initial implementation should not claim physics
support merely because it exposes a callback.

`Project` owns a `SceneHost` or receives a stable reference to one. Scene
changes are requested from callbacks and applied after the active world
traversal returns, matching the legacy deferred-change behavior and existing
`SceneHost` guarantees.

### 3. Project manifest and asset roots

Extend `wednesday.project` to include:

- `name`;
- `main_scene`;
- `window` with width/height;
- optional `renderer.backend`;
- optional `renderer.vsync`;
- optional `asset_root` for project-relative assets.

Keep schema versioning and explicit rejection of unknown required features.
Do not put client source paths, compiled DLL names, or arbitrary command-line
options in the manifest.

The project manifest resolves paths relative to the manifest. The runtime
loads the initial scene through the engine's asset/serialization boundary and
passes any load failure back to the application host.

### 4. Live scene and render integration

Introduce an engine-owned renderable-node interface rather than making
`World` depend on Diligent or `CpuStaticScene`.

The initial design can use one built-in `StaticMeshNode` that:

- owns or references an immutable imported static scene/mesh resource;
- exposes a render-frame contribution;
- participates in enter/process/exit lifecycle;
- uses the world's transform for placement.

The renderer adapter creates a snapshot from the active world:

- resolves live node transforms;
- gathers visible/renderable contributions;
- applies camera/light nodes;
- submits immutable frame data to the existing renderer.

The snapshot must not retain mutable node pointers. Scene mutation remains
owner-thread-only and deferred at the existing safe points.

This is a narrow adapter, not a general component system. A later phase can
add components or an ECS only when measured workloads require it.

### 5. Built-in game-facing nodes

Phase 6 should add only the nodes needed to make a basic game:

- `StaticMeshNode`;
- `CameraNode` with the existing camera parameters;
- `DirectionalLightNode`;
- perhaps `SpawnNode` or `SceneRoot` only if a concrete test requires it.

Client game-specific nodes subclass `Node` and override lifecycle callbacks.
They may hold engine-owned resources and emit render contributions through
the supported adapter, but they cannot call renderer APIs directly.

### 6. Client target structure

Add a sample client target that demonstrates the final contract:

- `clients/TestApp` becomes a real project target, not a monolithic test
  harness;
- `TestApp` defines `create_project`;
- the runtime host launches it from a project manifest;
- a small project fixture contains `project.wproj`, a main scene, and assets;
- automated tests use a bounded frame limit and a fixed project fixture.

Keep test-only capture and verification options in the TestApp project or
test harness, not in the engine runtime.

## Work sequence

1. **Application host and project factory**
   - Define the public `ApplicationHost`, `ProjectContext`, and factory contract.
   - Move process-loop ownership out of `TestApp` and into the engine.
   - Preserve explicit bounded runs for tests.

2. **Project manifest and runtime configuration**
   - Extend and version `wednesday.project`.
   - Resolve project-relative scenes/assets.
   - Add clear project, scene, renderer, and client-factory diagnostics.

3. **SceneHost ownership in Project**
   - Give `Project` a scene host and active-world lifecycle.
   - Connect deferred scene requests to project-relative loading.
   - Add client callbacks for scene enter/process/exit through nodes.

4. **Render-world adapter**
   - Introduce the minimal renderable-node interface and static mesh/camera/
     directional-light nodes.
   - Build immutable renderer snapshots from active-world state.
   - Preserve existing renderer/resource ownership and backend behavior.

5. **Client target and runtime executable**
   - Extract TestApp project logic from `main`.
   - Add a runtime executable that loads a project manifest and invokes the
     client factory.
   - Build and run a sample project through the new boundary.

6. **Testing and documentation**
   - Add headless tests for project lifecycle, manifest validation, scene
     replacement, and render snapshot extraction.
   - Add bounded D3D12/Vulkan integration tests for a project-loaded scene.
   - Document client project creation, scene construction, lifecycle callbacks,
     asset paths, and scene transitions.

## Acceptance gates

- A client can implement only `Project` plus `create_project` and build a
  runnable game target without including renderer or window internals.
- The runtime loads a project manifest, enters the initial scene, processes
  frames, renders it, and shuts down cleanly.
- Scene changes requested by a node callback complete after the callback stack
  has returned and never invalidate active traversal.
- Live-world mutations remain owner-thread-only and safe at documented
  lifecycle points.
- Static mesh, camera, and directional-light nodes produce the same visible
  output as the existing static scene path on D3D12 and Vulkan.
- Project-relative scene and asset paths resolve consistently in CLI/tests and
  installed/runtime layouts.
- Headless core tests do not require a graphics SDK or GPU.
- Debug and Release builds/tests pass with bounded project-run integrations.

## Explicitly deferred

- Full ECS/components, reflection, serializable arbitrary node types, and
  prefab/actor systems.
- Physics backend, rigid bodies, collision queries, and fixed-step physics
  integration.
- Audio, scripting, networking, save-game systems, and gameplay state
  persistence.
- Editor viewports, ImGui, in-game UI, post-processing, and arbitrary shaders.
- Hot reload, resource residency, streaming, asset caching, and shared GPU
  handles beyond the current per-run lifetime.
- A feature-for-feature port of legacy managers or legacy container/allocator
  infrastructure.

## Definition of done

Phase 6 is complete when a separate client project can be built against the
engine, loaded by the runtime, own an active world, process gameplay callbacks,
transition scenes safely, and render static scene content through engine-owned
interfaces. The renderer remains a subsystem, not the application contract.
