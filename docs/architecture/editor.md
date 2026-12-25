# Editor

The editor is the `teserra_editor` library (layer 8, above the engine) and the programs built on it. This page grows with the editor (#129); the decisions are in [ADR-0050](../adr/0050-editor-documents-and-undo.md), and the plan before it in [editor and scripting (future)](editor-and-scripting-future.md).

What exists so far is the part without a window: a document of a scene, its history and the edits every editor offers (#1021), and playing the scene (#1024). The window (#1022) draws a document and turns clicks into edits; everything on this page runs in tests without a window or a GPU.

## Documents

An `editor::Document` is one scene being edited: a `scene::Scene` that the caller makes, the `SceneSchema` it is read and written with, the path of its file, the history of its edits and the selection. The scene can be one of the App's (`App::scenes()`), so the editor's window shows it in a game view.

```cpp
scene::Scene& edited = app.scenes().create("Edited");
editor::Document document(edited, schema);
document.open(text, "assets://levels/cave.tscene");   // the text of the file
// ... edits ...
if (document.modified()) {
    const Result<std::string> saved = document.save();  // the text to write
    // write it to document.path(), then:
    document.markSaved();
}
```

- The document does not read or write files: the caller does, so saving can fail without the document believing it is saved.
- `modified()` is true while the history is not where it was at the last save. Undoing back to the save makes the document clean again.
- While a scene is edited, the systems that run on it should only show it (#1026). [Play](#play) runs a copy.

## Selection

The selection is a list of stable ids (`StableId`, the ids of the scene file), in the order the entities were selected, not entity handles. An undo that makes an entity again makes it with the same id, so it is still selected. `selectedEntities()` gives the entities that exist, `select()` takes ids or entities, and selecting is not an edit: undo does not go back over it.

## Undo

Every change goes through `Document::change()`, with the entities it touches:

```cpp
const ecs::Entity touched[] = {crate};
document.change("Move", touched, [&](ecs::World& world) -> Result<void> {
    world.get<scene::Transform>(crate).position.x += 1.0F;
    return {};
}, editor::ChangeOptions{.mergeKey = dragId});
```

- Before the change runs, the document writes the touched entities as text (`scene::writeEntities()`, [ecs.md](ecs.md#some-entities-of-a-scene)); afterwards it writes them again with the entities the change made, which it finds by their new stable ids. The history keeps the two texts, the ids made and destroyed, and the selection before and after.
- **Undo** destroys what the edit made and reads the text from before onto the world (`scene::updateEntities()`, which makes destroyed entities again with their ids). **Redo** destroys what it destroyed and reads the text from after.
- So no edit has undo code of its own, and a game's components undo like the engine's. The one rule: `touched` names every entity the change changes or destroys. A change that destroys an entity it did not name fails an assertion.
- A change that fails returns its error and is not recorded; it must leave the world as it was.
- **Gestures.** Changes with the same `mergeKey` are one step while the gesture is open: a drag of a hundred mouse moves undoes in one go. `closeGesture()`, when the mouse is let go, or any other edit, undo or redo ends it.
- The history keeps the last 256 edits (`DocumentOptions::historyLimit`).

## Edits

`<teserra/editor/edits.hpp>` has the edits of every editor, each one step of the history:

| Edit | What it does |
|---|---|
| `createEntity()` | An entity with a `Name` and a `Transform`, below a parent if given, selected |
| `deleteEntities()` | Destroys entities with everything below them; the entities that refer to them are touched too, so undo points a camera back at the door it followed |
| `copyEntities()`, `pasteEntities()` | Copy writes the trees as text, which a paste reads as new entities with ids of their own, in the same document or another; the copies are selected |
| `duplicateEntities()` | A copy pasted next to the originals |
| `setParent()` | Moves entities below another or to the top; refuses to put an entity below itself |
| `rename()` | Sets or takes off the `Name` |
| `addComponent()`, `removeComponent()` | A component of the schema by its name |

`<teserra/editor/tile_edits.hpp>` has the edits of a tilemap tool (#1033), for the layer of a map that a `TileTarget` names and with a `scene::TileBrush`, which is a tile, a [terrain](renderer.md#terrains) or, empty, an eraser:

| Edit | What it does |
|---|---|
| `addTileLayer()` | An empty layer on top of the others |
| `paintTiles()` | The cells on the line between two positions of the mouse; with one gesture, a whole stroke is one step |
| `paintTileRect()` | Every cell of a rectangle |
| `fillTiles()` | The connected area that holds the same tile or the same terrain, up to a rectangle such as the cells in view |
| `paintLayout()` | An area made from rules and a seed ([generated maps](renderer.md#generated-maps)), each kind of ground with its own brush |

- A terrain picks each tile from its neighbors, as `paintTerrain()` does in code. With the tileset's terrains in `TileTarget::terrains`, a terrain that is painted over or erased closes its edges as well, and a fill takes an area of it as a whole although its tiles differ.
- An edit that changes no tile is no step of the history.
- An edit writes the whole map twice, as every edit writes what it touches. One move of the mouse in a stroke takes about 3 ms on a map of 256 x 256 tiles and 10 ms on one of 512 x 512 (Release, one layer), so split larger levels into several maps (#1056 is to make this cheaper).

A tool's own edit is a `change()` of the same kind. Editing one field through the field tables comes with the inspector (#1026).

## Play

An `editor::PlaySession` (#1024) plays the scene of a document in the editor. It runs a copy, so the document, its history and its selection stay what they were whatever the game does:

```cpp
editor::PlaySession session(document, addGameSystems);   // void addGameSystems(scene::Scene&)

// In the App's update callback, once per frame:
session.update();
app.setGameView({.size = pixels,
                 .shownAt = viewport,
                 .input = session.running(),
                 .scene = &session.shown().scene(),
                 .running = session.running(),
                 .singleStep = session.stepping()});
```

- **`play()`** writes the document as text, as a save does but not to a file, and reads it into a new scene, so unsaved edits play too. The function given to the session adds the systems, events and resources of the game to that scene first, for each play; without one, only the engine's systems run. Its Startup systems run in the first frame.
- **`pause()`** holds the copy, and `play()` goes on with it. **`step()`** runs one frame and holds it again. The frame of a step takes one fixed step (`GameView::singleStep`) however fast the window draws, so each one moves the physics.
- **`stop()`** empties the copy, which stops its sounds, and throws it away. The App may still be in a frame with that scene, so the session destroys it an `update()` later.
- **`shown()`** is the document that panels show: the copy while it plays or is paused, and the edited one otherwise. The copy has the same stable ids and starts with the same selection, so the hierarchy and the inspector work on the running game. Edits made there have a history of their own and are lost with the copy.
- What a game keeps outside the scene, such as files it saves or statics, is not copied.

The buttons and the frame around the viewport that shows a game is playing come with the window (#1022).

## A game's own editor

The editor is a library so that a game can build its own editor with its components and systems compiled in ([ADR-0050](../adr/0050-editor-documents-and-undo.md)): the editor program gets the game's `SceneSchema` entries and the function that adds its systems, and the engine ships one built the same way with the engine's components only. A game never links the editor. This comes with the window and projects (#1022, #1025).
