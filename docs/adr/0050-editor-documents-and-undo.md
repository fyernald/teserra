# ADR-0050: Editor documents, undo by entity snapshots, and editors that games build

- **Status:** Proposed
- **Date:** 2026-12-25
- **Related:** #129 (the editor), #1021 (this slice), #1019 (some entities of a scene), #1024 (play in the editor), #1026 (components for tools), [ADR-0013](0013-dear-imgui-debug-ui-and-editor.md), [ADR-0034](0034-scene-file-format.md), [editor and scripting](../architecture/editor-and-scripting-future.md), [editor](../architecture/editor.md)

## Context

The editor changes scenes, and every change has to be undone and redone, tested without a window, and kept apart from the look of the program, which will change (the first mockup is a start, not the final design). Three things have to be decided before the editor's window is written:

- **How undo works.** The editor changes components that it did not write: the engine's own and the game's. An undo that needs code for each kind of change (each component, each tool) grows with the engine and misses whatever a game adds.
- **What a document is.** A scene file, whether it is saved, what is selected, and the history.
- **How a game puts its own components and systems in the editor.** A game's component can only be shown, saved and played by code that knows it, and C++ has no plugins that load safely across compilers and builds.

What already exists: scene files with stable ids that never change (ADR-0034), and since #1019 the text of some entities of a scene, that text read back onto the same entities (`updateEntities()`), as copies (`copyEntities()`), and the entities that refer to a set (`entitiesReferringTo()`).

## Decision

**Undo is by snapshot of the entities an edit touches.**

- An edit names the entities it touches and then changes the world in any way: a field, a component added or taken off, a parent, entities made or destroyed. Before it runs, the document writes the touched entities (`writeEntities()`). Afterwards it writes them again, together with the entities that the edit made, which it finds by the stable ids that are new.
- An edit in the history is that pair of texts, the ids it made, the ids it destroyed, and the selection before and after. **Undo** destroys the entities it made and reads the text from before onto the world (`updateEntities()`, which makes destroyed entities again with their ids). **Redo** destroys what it destroyed and reads the text from after. The same ids come back each time, so a later edit that names an entity still finds it after an undo and a redo.
- A delete touches the trees it destroys and the entities that refer to them (`entitiesReferringTo()`), so its undo points a camera back at the door it followed.
- No edit has undo code of its own, and a component that a game adds is undone like the engine's. An edit that changes an entity it did not name is a bug in that edit: tests check each built-in edit by comparing the scene file before and after undo.
- **Gestures merge.** An edit can carry a merge key. While the newest edit is open and has the same key, a new one replaces its "after" and keeps its "before", so a drag is one step. The editor closes the gesture when the mouse is let go.
- The history keeps up to 256 edits (oldest dropped first) and remembers the edit at which the file was saved: the document is modified when the history is not at that point, so undoing back to the save makes it clean again.

**A document** is one scene, in a `scene::Scene` that the caller makes (so it can be a scene the App draws), the schema it is read and written with, the path it is saved to, its history, and its selection. The selection is a list of stable ids, not entity handles, so it survives an undo that makes an entity again. While a scene is edited its systems do not change it (#1026 marks the systems that only show a scene). Copy writes the selected trees as text (`writeEntities()`), which is also what the clipboard holds, so a paste into another document or another editor works; paste and duplicate read it with `copyEntities()`.

**The editor is a library, `teserra_editor` (layer 8, above the engine), and a game builds its own editor.**

- An editor program is a few lines of `main()` that make an `editor::Editor`, give it the game's components (the same `SceneSchema` entries the game reads its scenes with) and the game's systems (the function that adds them to a scene, used for play in the editor, #1024), and run it. The engine ships one built this way with the engine's components only, for projects without code.
- A game's code is compiled into its editor, so nothing is loaded at run time, nothing has to match between two builds, and the editor sees the game's types as the game does.
- A game never links the editor, and the editor reaches the engine only through public headers, as a game does.

**The look is separate from the logic.** The document, its edits and the history have no ImGui in them and are tested without a window or a GPU. The window (#1022) draws a document and turns clicks into edits; its colors, fonts, icons, spacing and panel layout come from one theme and one layout description, so polishing the look does not touch the edits.

## Alternatives considered

| Option | Why not (or why not now) |
|---|---|
| **The command pattern with undo code per command** | The classic design, and cheaper in memory, but every kind of change needs its own inverse, which is where undo bugs live, and a game's components would need their own commands. Snapshots get every component right for free. |
| **A snapshot of the whole scene per edit** | Simplest, but a scene of thousands of entities written for each drag step costs too much time and memory. Only the touched entities are written. |
| **Undo through the ECS: record every component write** | Precise, but every write to a component would go through a recording layer, and systems and tools that write components directly would bypass it. |
| **A game's components loaded from a shared library** | No rebuild of the editor for a new component, but a C++ ABI that matches between the game and the editor is not something the engine can promise across compilers and builds. Dynamic libraries stay a possible later step (scripting, ADR-0014). |
| **Undo kept by the window** | Quicker to start, but it would tie the history to ImGui and make it untestable without a window. |

## Consequences

**Positive**
- Every edit, the game's included, undoes and redoes the same way, and a test can check any edit by comparing scene files.
- The selection and references survive undo and redo, because the ids do.
- The window can be redesigned without touching how scenes change.

**Negative / costs**
- An edit writes its entities twice, as text. For a drag of a few entities this is small; an edit over thousands of entities (select all, move) is slower than commands would be. If it shows in the editor, an edit can keep the parsed text, or write only the touched components. Since #1056 a change that joins an open gesture writes no text until the gesture ends, and a step keeps only the part of its texts that differs, made whole again from the entities when it is undone or redone, so large tilemaps stay fast and small in the history.
- An edit must name everything it changes; one that forgets an entity cannot be undone fully. The built-in edits are tested for it.
- A game rebuilds its editor when its components change, as it rebuilds itself.

**Follow-up work**
- #1021: the `teserra_editor` module with the document, the history and the built-in edits (create, delete, duplicate, copy and paste, parent, components and fields).
- #1022: the window, built on the document, with the look from one theme.
- #1024: play in the editor with the game's systems; #1025: the stock editor and a game's editor in a project.
- #1026: systems that only show, so an edited scene draws without changing.

## Revisit if

- Edits in real scenes are slow enough to feel (a drag that stutters), or the history uses too much memory.
- Games ask for components in the editor without rebuilding it.
