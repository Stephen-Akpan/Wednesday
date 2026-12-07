# Phase 2 serialization design

## Public API and dependencies

- Add `SceneSerializer` and `ProjectSerializer` entry points for deterministic
  string/file encoding, decoding, and project-relative scene resolution.
- Pin `nlohmann/json` 3.11.3 through CMake FetchContent and keep JSON types out
  of public engine headers.
- Add `wednesday validate <path>` and `wednesday inspect <path>` for the new
  `.wproj.json` project and `.wscene.json` scene formats.

## Ownership and lifetime

- A decoded scene returns a fresh, inactive `std::unique_ptr<World>`.
- Runtime handles and lifecycle state are never persisted; persistent IDs are.
- Project scene paths must be relative to the project manifest and resolve
  from its parent directory.

## File schema and compatibility

- Both roots include a format identifier and integer schema version `1`.
- A scene stores a single root node and recursively nested, ordered children.
  Nodes use the initial allowlisted type `Node`; each stores its persistent ID,
  name, local basis, and local origin.
- Unknown additive fields are ignored for version 1. Unknown node types,
  duplicate IDs, wrong required-field types, non-finite transforms, malformed
  JSON, and unsupported versions are explicit errors.
- Output uses stable key ordering and fixed indentation. Existing `.wproj` and
  `.scene.json` formats are not treated as this format.

## Verification

Add in-memory round-trip and rejection tests, a fixture project/scene, path
resolution checks, and CLI validate/inspect checks. Run the full CTest suite in
Debug and Release after implementation.
