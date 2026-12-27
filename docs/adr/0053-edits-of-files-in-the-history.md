# ADR-0053: The editor's edits of project files are steps of the document's history

- **Status:** Proposed
- **Date:** 2026-12-27
- **Related:** #1034 (timeline), #1033 (tileset editor), [ADR-0050 editor documents and undo](0050-editor-documents-and-undo.md), [ADR-0052 tileset files](0052-tileset-files.md), [editor.md](../architecture/editor.md#undo)

## Context

ADR-0050 records every edit as the text of the entities it touched, before and after, so undo needs no code per kind of edit. Some of what the editor edits is not in the scene but in a file of the project that the scene names: the timeline (#1034) changes a clip (`.tclip`) that an AnimationPlayer plays, and the tileset editor (#1033) a tileset (`.ttileset`) that a TilemapRenderer draws. #1034 asks that every change of a key be in the undo history, and the person expects Ctrl+Z to take back a key moved in the timeline the same way it takes back an entity moved in the viewport, in one history, in the order the changes were made.

A clip cannot move into the scene to make this true: a clip file is shared by every entity and scene that plays it, and a game loads it by path.

## Decision (proposed)

An `Edit` of the history is of entities, as before, or of one file: `Edit::file` names the file's virtual path, and `before` and `after` hold the file's text. `Document::changeFile(label, path, text, mergeKey)` reads the file through `DocumentOptions::files` (the App's mounts), writes the new text, loads the file's asset again when it is loaded (`AssetRegistry::reload()`), and pushes the edit. Undo writes the text from before and loads the asset again; redo writes the text from after. Edits of the same file with the same merge key are one step while the gesture is open, as a drag of entities is; an edit of entities never merges into an edit of a file.

The file must exist: making a file is not an edit (the timeline's New clip writes the file and records the AnimationPlayer that plays it as an edit of the entity). A document without files (a test, a tool) edits none.

## Consequences

- One history for the scene and the files its editors change, with no undo code in the timeline or the tileset editor: they write the file's new text and the document does the rest.
- The file is written at once, as the editor's other asset tools do; the scene's save point still counts the step, so the scene shows as changed until it is saved, though the file is already on disk.
- A file changed outside the editor after an edit is overwritten by an undo with the text from before that edit. Hot reload already shows such changes; the editor does not merge them.
- The history keeps the whole text of a file twice per step, which is fine for clips and tilesets of a few kilobytes and is the same cost an entity edit has (#1056 is about large ones).

## Alternatives considered

| Option | Why not |
|---|---|
| **A history of its own for each file editor** | Two Ctrl+Z orders for one window: an undo in the viewport would skip a key moved after it, and the person would have to know which panel has the focus. |
| **Clips inside the scene, in the AnimationPlayer** | A clip is shared by the scenes and prefabs that play it and loaded by path by games (ADR-0039's `.tclip`); copying it into each entity would break that. |
| **A command per kind of file edit, with its own undo code** | The pattern ADR-0050 left on purpose: every new editor would need undo code, and its bugs. |
