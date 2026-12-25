# Editor

The editor is the `teserra_editor` library (layer 8, above the engine) and the programs built on it. This page grows with the editor (#129); the decisions are in [ADR-0050](../adr/0050-editor-documents-and-undo.md), and the plan before it in [editor and scripting (future)](editor-and-scripting-future.md).

Two parts: a document of a scene, its history and the edits every editor offers (#1021), which need no window; and the window (#1022), which draws a document and turns clicks into edits. Both run in tests without a window or a GPU: the window's tests draw it in an ImGui context of their own.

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
- While a scene is edited, the systems that run on it should only show it (#1026). Play in the editor (#1024) runs a copy.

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

A tool's own edit is a `change()` of the same kind. Editing one field through the field tables comes with the inspector (#1026).

## A game's own editor

The editor is a library so that a game can build its own editor with its components and systems compiled in ([ADR-0050](../adr/0050-editor-documents-and-undo.md)): the editor program gets the game's `SceneSchema` entries and the function that adds its systems, and the engine ships one built the same way with the engine's components only. A game never links the editor. This comes with the window and projects (#1022, #1025).

## The window

`editor::EditorWindow` is the window of the editor, drawn with the ImGui of the App's debug UI (the stock editor keeps it open). Around a dock space it has a menu bar, toolbars and a status bar; in the dock space, docked panels.

```cpp
editor::EditorWindow window;                 // the dark theme
editor::addStandardActions(window, document);
editor::addStandardPanels(window);
window.prepare(&app.mounts());               // docking and the theme's font, before the first frame
app.run(edited, {.update = [&](engine::App& running, f32) { window.draw(document, &running); }});
```

The look will change as the design is polished, so the window keeps what it shows apart from how it shows it:

- **The look** is a `Theme`: its colors (`ThemeColors`: window, panel, bars, fields, text, the orange accent, the colors of the axes, warnings and errors), its sizes (`ThemeMetrics`: font size, spacing, padding, rounding, the heights of the bars, the width of the inspector's labels) and its fonts. `applyTheme()` fills ImGui's style from it, and the panels draw with those and with theme colors only, never one of their own. `Theme::dark()` is the first design; `setTheme()` changes the look of the running editor. Icons are an `Icon` enum: with an icon font a theme draws glyphs, without one `iconText()` gives short words.
- **Actions** are the commands (`Actions`, `Action {id, label, icon, shortcut, run, enabled, checked}`): undo, delete, a new entity. Menus (`Menu`) and toolbars (`Toolbar`) are lists of action ids, so a command is written once and can be put in a menu, on a toolbar and on a key; a game's editor adds its own. A toolbar puts the ids after `"|"` at its right end.
- **Panels** are objects of their own (`Panel`: a title, the `DockArea` where the default layout puts it, and `draw()`), and see the editor only through an `EditorContext` (the document, the theme, the actions and the App). A panel can be changed, replaced or left out without touching the others.
- **The layout**: the first frame docks each panel in its area, as the design has it (the outliner left above, the viewport in the middle, the inspector right, the console below the viewport). Panels can be dragged to other places; `saveLayout()` and `loadLayout()` keep where they are as ImGui's settings text, and Window > Reset layout brings the default back. The Window menu opens and closes panels.
- **Gestures**: a value dragged in the inspector is one step of the history until the user lets go of the mouse (the window closes the document's gesture then).

### Outliner

The entities of the scene as a tree, each with its name and its kind (`entityKind()`: Camera, Sprite, Tilemap, Light, or the first component that is not a common one). `outlinerRows(document, search, collapsed)` makes the rows without ImGui: top entities by stable id, children in the order they were attached, and with a search only what matches, any case, with the parents that lead to it shown greyed. A click selects, Ctrl+click adds to the selection, a double click renames, and dragging a row onto another makes it a child of it (onto the empty space below the rows, a top entity), each an edit.

### Inspector

The name of the selected entity and each of its components, with every described field edited by its type (`fieldWidget()`): numbers dragged or typed, vectors with one box an axis in the axis colors, rotations in degrees, colors with a picker, enumerations by name, text. Each change is an edit of the document; Add component lists the components of the schema the entity does not have, and the x of a component takes it off. Components keep some members in their scene codec rather than in a field table; those come into the inspector with #1026.

### Viewport

The scene, drawn by the App into a texture of the panel's size through the editor's own camera (`App::setGameView()`, [renderer.md](renderer.md#render-targets)), with a grid whose step follows the zoom (`gridStep()`) and the axes in their colors. The wheel zooms around the mouse, the middle or right button pans, and the corner shows the world point under the mouse. `ViewCamera` does the math without ImGui.

The left button selects (`view_tools.hpp`, which needs no ImGui either):

- **A click** picks what is drawn on top under the mouse (`pickEntity()`): the higher sprite layer, then the higher sort depth, then the smaller box. An entity without a sprite is a small square around its position. Ctrl adds to the selection or takes out of it.
- **A box** dragged from empty space selects the entities whose position is inside it (`entitiesInBox()`).
- **The tools**, Select, Move, Rotate and Scale on Q, W, E and R (`addViewportActions()`, on the main toolbar and the Edit menu), draw their handles at the middle of the selection: arrows for x and y and a square for both, a ring, or arms with square ends. `handleAt()` finds the handle under the mouse.
- **A drag** (`TransformDrag`) changes the Transform of every selected entity as one step of the history, whatever the number of frames. A child moves in the world, through the inverse of its parent's matrix. A turn or a scale goes around the middle of the selection, so the entities keep their places around each other.
- **Snapping** (`Snapping`, the bar above the view, Shift+G) puts the first selected entity on a whole step and moves the others with it. With *Pixels* the step is one pixel of the art, `1 / PixelSnap::pixelsPerUnit` (16 per unit when the scene sets none), so a sprite lands on the same pixel grid that the renderer snaps to. Turns snap to an angle, scales to a factor.

### Console

The App's log, filtered by level and text, as the debug UI's log console draws it.

## The stock editor

`tools/editor` builds `teserra_editor_app`: the window with the standard actions and panels, and the engine's own components. It mounts the files next to it as `editor://` (the font of the window), and stops the game time of the scene it edits, so nothing moves while it is edited until only the systems that show a scene run on it (#1026).

