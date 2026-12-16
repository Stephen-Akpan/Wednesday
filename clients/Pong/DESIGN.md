# Pong Client Design

## Public API and dependencies

- `PongSimulation` is a standalone client simulation in `PongSimulation.hpp/.cpp`.
- `PongProject` is a `Wesd::Project` implementation in `main.cpp`.
- Dependencies: application host/display, GLFW display factory, engine input, scene world/render nodes, renderer manager, and CPU scene data.

## Ownership and lifetime

- `PongProject` retains `EngineContext` for input access.
- The world owns all scene nodes. The project retains only their `NodeHandle` values.
- The renderer owns GPU resources and is initialized/shut down by `PongProject`.
- One CPU unit-quad scene resource is shared by every static mesh node.

## Scene and serialization impact

- The world is constructed programmatically; no `.wproj` or `.scene.json` file is required.
- Node transforms are fixed-layout and updated in place. No runtime add/remove mutations are used.
- The implementation does not add serialization properties.

## Verification plan

- Unit-test paddle clamping, wall/paddle collision, scoring, serve reset, match reset, and delta handling.
- Build `Pong` and run frame-limited D3D12/Vulkan smoke tests.
- Run interactively to verify input, resizing, Escape, score console output, and shutdown.

## Implementation friction

### Engine-context access

The project had to retain `EngineContext&` only to read `InputBus`. This is backwards: `Project` already belongs to `ApplicationHost`, and host callbacks should receive the runtime services their client code needs.

`Project` can also expose input only indirectly through a display manager or by storing an engine reference in every client project. Neither arrangement is clean. The preferred shape is to let `begin_frame`/`process` receive a scoped `FrameContext` containing input, display, workers, and logging, or expose read-only input through `Project` as a normal host-provided dependency.

Why it matters: a project should not become responsible for service lifetime management or have to thread `EngineContext&` through constructors merely to process a key state.

### Renderer ownership in every project

`PongProject` manually owns `RenderingManager`, initializes it, extracts a snapshot, renders each frame, and shuts it down. That is more lifecycle policy than a Pong client should need.

The host or a renderer-backed project base should own this lifecycle and call a smaller client hook or snapshot supplier. A suitable API might provide renderer initialization from the initial world, `update_frame`/`render` callbacks, and guaranteed shutdown. Environment-specific renderer setup can remain explicit, but finalization and error propagation should not need to be repeated by every project.

Why it matters: all renderer-backed clients currently repeat the same resource and error-handling code, making lifecycle bugs likely and making headless projects accidentally host renderer concerns.

### Snapshot extraction and rebuilding

The renderer example requires the project to extract a complete render snapshot once for initialization and again for every frame. Pong also explicitly rebuilds and passes the snapshot in `end_frame`.

This is workable, but the snapshot API is easy to misuse and is not clearly tied to the active world. A stable scene/world could provide a snapshot view or let the rendering layer extract from the active world after a frame. The API should have a well-defined distinction between a borrowing snapshot view and a transferred frame snapshot.

Why it matters: a data rebuild can be added to every frame, and the client must remember all snapshot fields that must be copied forward.

### CPU geometry construction

Pong had to construct a complete `CpuStaticScene`, `CpuMesh`, material, vertex, index, node, and root-node graph to render one unit quad. That is asset-import data shape, not a gameplay primitive API.

The engine should provide a built-in rectangle/quad primitive or an explicit mesh-batch helper for procedural geometry. If a CPU scene remains necessary, clients should receive a small validated constructor rather than assembling the serialization-oriented graph manually.

Why it matters: a simple Pong shape currently costs many unrelated data structures and is a poor onboarding example.

### Fixed scene layout

Pong uses five fixed static mesh nodes and updates their transforms each simulation step. This matches the current renderer/resource assumptions, but it is an artifact of implementation detail rather than a visible gameplay limitation.

The node API should make stable dynamic resources and transform updates normal, with clear thread ownership and no undocumented requirement to avoid add/remove mutations. It should also document whether transform mutation is deferred or immediate and whether a fixed layout is required only as an optimization.

Why it matters: new clients must infer render lifetime rules from engine internals and examples instead of discovering them from a clear scene mutation contract.

### No text or UI feedback

Pong cannot display scores or instructions inside the window. It prints scores to the console and has no title-update API.

The engine needs a basic runtime UI/text layer that is separate from Editor ImGui. At minimum, it should support score labels and centered game-state text. Display title updates should be an optional convenience, not a substitute for in-game feedback.

Why it matters: even a two-player Pong client must use engine-external console output for the most basic player-facing state.

### Directional-light configuration is easy to confuse

Pong does not need lighting for a flat 2D court, but it adds a directional light because a static mesh node is otherwise not as clearly visible in the renderer test. The light API, renderer options, and scene node can each describe lights, making the source of truth unclear.

The client needs one documented convention for setting scene lighting: scene node lights for authored worlds, options for smoke-test fallbacks, and explicit precedence. Duplicate configuration paths should be avoided or clearly named.

### Camera setup is verbose

Pong has to create a `CameraNode`, set a vertical FOV, set position, and rely on the node forward convention. It cannot choose a concise orthographic or 2D camera mode.

For 2D gameplay, the engine should provide an orthographic camera preset or a 2D camera node. The API should state which axis is screen X/Y and where depth/Z lives.

Why it matters: a 2D demo currently must reason about perspective, FOV, clip planes, and camera forward even though all gameplay uses XY coordinates.

### Argument and renderer backend handling

Pong duplicates backend parsing and frame-limit parsing in `main.cpp`. Backend values are an enum at one layer and strings at the CLI layer, while frame limits are also handled by `ApplicationHostOptions`.

This could be improved by a host-owned common option parser or a typed application options structure. Clients should only define their own options and receive the host frame limit through `ProjectContext`; they should not parse and validate generic host options independently.

### Renderer-only client API

The Pong executable is only registered when `WEDNESDAY_BUILD_RENDERER=ON`. It also assumes Diligent-backed native window support. The normal `wednesday_core` library and test executable do not expose a renderer-independent display package that Pong could share.

The client target should inherit clearly named core, platform, and renderer components with no hidden transitive assumptions. CMake should make optional renderer integration explicit and reject a renderer client without the required targets in one clear configuration step.

### Validation and error handling

Pong turns renderer `EnvironmentUnavailable` and ordinary renderer failures into a generic exception. The design has a status enum but no project/host convention that maps status to exit code consistently.

The host should normalize client-external launch failures into a typed process result with exit code, diagnostic, and cleanup guarantee. Pong should not need to know that a result without success is a launch failure or a normal frame failure unless it opts into that distinction.

## Architectural rule to preserve

These observations are not reasons to bypass the existing scene or renderer APIs in the initial implementation. The game deliberately uses the current interfaces and records friction for a later application-facing redesign. Engine changes should be made only after a separate API review, with headless behavior and existing runtime/editor clients considered.
