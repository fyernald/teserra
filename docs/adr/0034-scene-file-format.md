# ADR-0034: Scenes and prefabs as versioned JSON with stable entity ids

- **Status:** Proposed
- **Date:** 2026-12-12
- **Related:** #582 (scene serialization and prefabs), #129 (editor), #597 (the 1.0 epic), [ADR-0020 generational handles](0020-generational-handles.md), [ADR-0025 JSON](0025-json-yyjson.md), [ecs.md](../architecture/ecs.md#component-types-and-metadata), [assets.md](../architecture/assets.md)

## Context

A scene can only be built in code today. The editor, level files, play-in-editor (a copy of the edited world) and save games of whole worlds all need a scene to be written down and read back. The component metadata already records each component's stable name and optional field descriptors (`ComponentFields`), but nothing consumes them.

What the format must do:

- Round-trip every built-in component and any game component that registers its fields.
- Survive the engine's own changes: fields added, renamed or removed between versions.
- Refer to entities and assets stably. Entity handles are indices with generations (ADR-0020) and mean nothing in a file; assets have virtual paths and ids.
- Be diff-friendly and mergeable in version control, which matters for scenes more than for most assets.
- Describe prefabs: a tree of entities that a scene instantiates, with per-instance overrides.

## Decision (proposed)

- **JSON text**, one file per scene (`*.scene.json`) and per prefab (`*.prefab.json`), read with the existing yyjson-backed `assets::JsonDocument` and written with `assets::JsonWriter`. A top-level `"version"` (an integer, bumped when the layout changes) comes first, as in the save data files, and each version has a migration function.
- **Entities have stable ids** in the file: a 64-bit number written as a short hex string, unique in the file, chosen at creation and never reused. Parents, targets of components (`CameraFollow::target`) and prefab links use these ids. Loading maps them to fresh `ecs::Entity` handles.
- **Components by registered name**: `{"id": "9f2c...", "name": "Hero", "components": {"Transform": {"position": [0, 1, 0]}, "SpriteRenderer": {...}}}`. Fields come from the `ComponentFields` descriptors, in a fixed order. A field with its default value is left out, so files stay small and a default that changes between versions is a deliberate migration. An unknown component name is kept as raw JSON and written back unchanged, so a scene made with a newer engine or a game's plugin does not lose data on a round trip.
- **Assets by virtual path** (`"assets://sprites/hero.png"`), with the `AssetId` beside it once the editor assigns ids; a move in the editor updates the references.
- **Prefabs** are the same entity trees with their own ids. An instance in a scene is `{"prefab": "assets://prefabs/goblin.prefab.json", "id": "...", "overrides": [{"path": "<entity id>/SpriteRenderer/tint", "value": [1, 0, 0, 1]}]}`: a list of path and value patches over the prefab, applied after the prefab is instantiated. Nested prefabs work the same way.
- **Codecs for what a field table cannot describe** (#662). A component with an asset, a `std::variant` or a list (`Camera`, `SpriteRenderer`, `Tilemap`, ...) has a `SceneCodec<T>` that writes and reads the members of its JSON object that no field describes; the field table still handles every plain field. This is a scoped exception to "each game component writes itself" in the alternatives below: the editor can inspect every described field, and a codec is the escape hatch for the rest, used by the engine's own components first.
- **Hot reload**: a changed scene or prefab file reloads like any asset; instances of a changed prefab are rebuilt with their overrides kept.
- The functions live in the **scene** module next to the components; the **assets** layer keeps only JSON.

## Alternatives considered

| Option | Why not (or why not now) |
|---|---|
| **A binary format** | Smaller and faster to load, but not diffable or mergeable, and hard to repair by hand. A cooked binary form for shipped builds can be generated from the JSON later (the asset pipeline, #607). |
| **YAML or TOML** | Friendlier to hand-edit, but another parser dependency, and the engine reads JSON everywhere already. |
| **Entity indices as ids** | Simple, but a deletion or insertion renumbers the file and every diff. |
| **A custom text format** | Maximum readability, but a parser and a long tail of edge cases for no gain over JSON. |
| **Each game component writes itself** | Flexible, but every game would repeat the work, and the editor could not inspect components it does not know. |

## Consequences

**Positive**
- The editor, play-in-editor, level files and prefabs share one format that humans and tools can read and merge.
- Unknown data survives a round trip, so engine and game can move at different speeds.
- Defaults left out keep files short, and the migration step is explicit.

**Negative / costs**
- Components must register their fields (`ComponentFields`), which is more work for game authors; the first slice should offer a macro to make it one line per field.
- JSON is larger and slower than binary; scene loading has to be measured against the performance baseline (#581) and a cooked form added if needed.
- Prefab overrides by path are fragile when a prefab's structure changes; ids inside the prefab, not names or indices, are what the paths use.

**Follow-up work**
- The break-down of #582, a golden-file test of the format, the editor's save and load (#129), the asset pipeline's cooked scenes (#607) and the async loading of scenes (#612).

## Revisit if

- Loading a 10 000-entity scene takes longer than a frame budget the baseline sets (then a cooked binary form is needed sooner).
- Merging scene files in real projects is painful (then a more structured text layout, or one file per entity).
- A game needs components whose fields cannot be described by `ComponentFields`.
