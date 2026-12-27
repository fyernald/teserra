# ADR-0054: Project files, a player program, and exports made by the editor

- **Status:** Proposed
- **Date:** 2026-12-27
- **Related:** #1025 (projects and export), #129 (editor), [ADR-0035 pack files and mods](0035-pack-files-and-mods.md), [ADR-0039 own file extensions](0039-own-file-extensions.md), [ADR-0050 editor documents](0050-editor-documents-and-undo.md), [editor.md](../architecture/editor.md#projects), [exporting a game](../guides/exporting-a-game.md#from-the-editor)

## Context

The editor opens one scene file at a time. Nothing says which folder is the game, which scene starts it, what its window is called or where its saves go; those live in the `AppConfig` of a game's `main()`. A game made only in the editor has no `main()` of its own, so it has nowhere to keep them and nothing to run it. An export (ADR-0035) is made by the game's build with `teserra_pack_assets()`, which needs CMake and a compiler.

#1025 asks for a project the editor opens, settings kept with it, and a game a person can give to players from the editor, with no editor code and no loose assets in it.

## Decision (proposed)

### A `.tproject` file

A project is a folder with a project file beside its assets folder. The file is versioned JSON with its own extension, as ADR-0039 asks:

```json
{"version": 1, "name": "Hunt the Wumpus", "window": {"size": [1280, 720], "resizable": true},
 "firstScene": "assets://levels/cave.tscene", "assets": "assets", "userDataName": "hunt"}
```

`engine::ProjectSettings` holds it; `parseProject()`, `writeProject()` and `readProjectFile()` read and write it. The assets folder is relative to the file and stays inside the project. `projectAppConfig()` turns a project into the `AppConfig` of the App that runs it: title, window, user data, and `assets://` mounted to the assets folder when it is there. In an export the folder is not there, so the App mounts `assets.tpak` beside the program as it does for every game. The project lives in the engine module, not the editor, because the player reads it too and holds no editor code.

### A player program, `teserra_player`

`tools/player` builds a program that runs a project: `teserra_player hunt.tproject` from its folder, or with no argument the `game.tproject` beside it. It makes the App from the project, opens the first scene and runs it, with hot reload of the scene while it runs. It links the engine only.

### The editor exports

`editor::exportProject()` writes the folder to give players: the player program renamed after the game (`programName()`), the libraries beside it, the project file as `game.tproject`, every file of the assets folder packed into `assets.tpak`, and the licence and third-party notices. Hidden files and the editor's autosaves stay out. The pack is made by `assets::packFiles()`, the same rules the pack tool uses (stored when compressed already or streamed, sidecars packed), which moved from the tool into the assets module so both give the same bytes. File > Export game in the stock editor writes it to `export/` beside the project and logs the result in the console. The stock editor opens a project from its command line (`teserra_editor_app hunt.tproject`), mounts its assets and opens the first scene.

## Consequences

- A game without code is a folder anyone can open in the editor, play with the player and export without a build. A game with code keeps its own `main()`, and can read the same project file with `projectAppConfig()`.
- The export is for the system the editor runs on: it ships the player built beside the editor. Exports for other systems need players built for them; they can be put beside the editor later.
- The pack rules are in one place; `teserra_pack` keeps its interface and calls them.
- The editor's build depends on the player's and copies it, the licence and the notices next to the editor.
- Not yet: the start screen with recent projects and new projects from templates, and editing the project settings in a window (#1032). The format is versioned (`kProjectFileVersion`) so settings can be added.

## Alternatives considered

| Option | Why not |
|---|---|
| **Keep the settings in the first scene** | A scene is one level; the window, the save folder and which level comes first belong to the game, and a second scene would have to repeat or contradict them. |
| **Export by running CMake from the editor** | Needs a compiler and CMake on every machine the editor runs on, for a game that has no code to build. Games with code keep their CMake export. |
| **Ship the editor in play mode as the player** | Ships editor code and its files to players, and the window and its panels would have to be hidden; #1025 asks for neither. |
| **Copy the assets folder instead of packing it** | Loose files are what ADR-0035 replaced: slower to ship, easier to break, and a player's stray edit would change the game. |
