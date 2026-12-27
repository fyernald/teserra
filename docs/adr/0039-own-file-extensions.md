# ADR-0039: Own file extensions for the engine's file formats

- **Status:** Proposed
- **Date:** 2026-12-17
- **Related:** #607 (asset pipeline), #129 (editor), [ADR-0017 shader pipeline](0017-shader-pipeline.md) (`.tshader`), [ADR-0025 JSON](0025-json-yyjson.md), [ADR-0031 fonts](0031-text-msdf-fonts.md) (`.tfont`), [ADR-0034 scene files](0034-scene-file-format.md), [ADR-0035 packs](0035-pack-files-and-mods.md) (`.tpak`), [assets.md](../architecture/assets.md#file-extensions)

## Context

The engine's binary formats have their own extensions: compiled shaders are `.tshader`, fonts `.tfont` and packs `.tpak`. Its text formats do not. Scenes, prefabs, property clips, sprite sheets, sprite clips, materials, material instances and import settings are all JSON files named `<name>.<kind>.json` (`level.scene.json`, `hero.png.asset.json`), and the loaders register the extension `json`, telling the formats apart only by the asset type a game asks for.

That has costs that grow with the editor and with the number of formats:

- **Nothing outside the engine can tell the formats apart.** A file manager, an asset browser, the editor's open dialog, a build step or a search shows a scene, a material and a Tiled tileset export all as "JSON". The editor (v2) needs to know what a file is from its name, to show the right icon and open the right panel, and to let a game associate `.tscene` with the engine.
- **The second extension is only a convention.** Nothing stops `level.json` or `level.scenes.json`; a typo still loads, so the convention drifts.
- **Engine files and foreign files look the same.** `hero.aseprite.json` (Aseprite's export) and `hero.sheet.json` (the engine's own sheet format) are both JSON with a similar name, though only one is the engine's to change.

The formats themselves are not the problem: JSON keeps them readable, diffable and mergeable in version control, which ADR-0034 chose for that reason.

## Decision (proposed)

### One extension per format, in the `t` family

Every file format the engine defines gets its own extension, `t` followed by the kind, like `.tshader`, `.tfont` and `.tpak`:

| Format | Extension | Was | Loaded as |
|---|---|---|---|
| Scene | `.tscene` | `.scene.json` | `scene::SceneFile` |
| Prefab | `.tprefab` | `.prefab.json` | `scene::Prefab` |
| Property clip | `.tclip` | `.clip.json` | `scene::ClipFile` |
| Sprite sheet | `.tsheet` | `.sheet.json` | `renderer::SpriteSheet` |
| Sprite clip | `.tanim` | `.anim.json` | `renderer::AnimationClip` |
| Material | `.tmat` | `.material.json` | `renderer::Material` |
| Material instance | `.tmatinst` | `.material-instance.json` | `renderer::MaterialInstance` |
| Import settings (sidecar) | `<file>.tmeta` | `<file>.asset.json` | `AssetImportSettings` |
| Animator | `.tanimator` | (any) | text for `scene::parseAnimatorDef()` |
| Dialogue | `.tdialogue` | (any) | text for `scene::DialogueDef::parse()` |
| Language table | `.tlang` | `.json` | `AppConfig::languageFiles` |
| Tileset ([ADR-0052](0052-tileset-files.md)) | `.ttileset` | (new) | `scene::Tileset` |
| Project ([ADR-0054](0054-projects-and-the-player.md)) | `.tproject` | (new) | `engine::ProjectSettings` |

- **The content does not change.** Each is still versioned JSON (ADR-0025, ADR-0034), written by the engine with `assets::JsonWriter` and readable in any text editor. Only the name says what it is.
- **The extension names the format, not the encoding.** If a format later gets a binary form (a cooked scene), it gets its own extension (`.tscenec`), so a name never needs looking inside to know how to read it.
- **Lowercase, one dot, at most nine letters.** A single extension is what the asset registry matches, what operating systems associate with a program, and what a file dialog filters on.
- **Formats the engine reads but does not own keep their own extensions:** PNG, WAV and Ogg, Tiled's `.tmj` and `.tsj`, glTF's `.gltf` and `.glb`, BMFont's `.fnt`, Aseprite's JSON export (`.json`).
- **Files a game chooses** (saves, settings and console config in `user://`) keep the name the game gives them; the engine only suggests one in its examples. They are the player's data, not assets, and renaming them would lose players' saves.

### The old names keep loading

- **Every loader registers its new extension and `json`.** A project made before this ADR loads unchanged; the loader is still chosen by the type the game asks for, as today. `json` stays for the sprite sheet and the sprite clip anyway, because they also read Aseprite exports.
- **A sidecar is looked for as `<file>.tmeta`, then as `<file>.asset.json`.** When both exist, `.tmeta` wins and the old one is ignored. Hot reload watches whichever is there.
- **No warning for the old names.** A warning on every load of a working project would be noise; the changelog, assets.md and this ADR say how to rename, and the editor (v2) can offer to do it. The old names are removed no sooner than 2.0, with a note in its migration guide.
- **The engine's own files, tests, examples and templates use the new names**, so nothing new is made with the old ones.

## Alternatives considered

| Option | Why not |
|---|---|
| **Keep `<name>.<kind>.json`** | Free, and editors highlight it as JSON with no setup, but tools, the operating system and the future editor still see one format, and the second extension stays a convention that typos break. |
| **One extension for every format, `.teserra`** | Shows whose file it is, but not what it is: the editor and a file dialog would have to read a file to know whether it is a scene or a material, and a game could not associate scenes alone with the engine. |
| **New extensions and a binary encoding** | A binary scene loads faster, but loses diffs and merges in version control, which ADR-0034 chose JSON for. A cooked binary form can come later under its own extension. |
| **New extensions only, dropping `json`** | Cleaner, but breaks every project made so far for no gain at run time; the old names cost one more entry per loader. |
| **Longer names (`.tscene`, `.tmaterial`, `.tmaterialinstance`)** | Clearer for the two material formats, but a 17-letter extension is cut off in file dialogs; `.tmat` and `.tmatinst` keep to the same length as the rest. |

## Consequences

**Positive**

- A file's name says which engine format it is, for the editor, a file dialog, a pack listing, a search and the operating system.
- Engine files and the files of other tools no longer look alike.
- No project breaks; renaming can happen at any time, one file at a time.

**Negative / costs**

- Editors do not highlight `.tscene` as JSON until told to (`files.associations` in VS Code, a file type in JetBrains IDEs); the getting-started guide says how.
- Two names for each format until 2.0, in the loaders and in the sidecar lookup: one more stamp read per watched asset with no sidecar while hot reload is on.
- Existing links, docs and scripts that build paths with the old names keep working but read as old; the engine's own were renamed with this ADR.

## Revisit if

- A format gets a binary or cooked form: add its own extension then.
- The editor needs to know a file's kind before the extension is enough (a scene that is also a prefab): add a `"kind"` member to the files instead.
- 2.0 is planned: decide whether to drop the old names.
