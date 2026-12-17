# Exporting a game

An export is the folder you give to players: your executable, one pack file with all the assets, and what the executable needs to run. This guide shows how to make it from the game template and what a game decides about mods. The design is in [ADR-0035](../adr/0035-pack-files-and-mods.md); [getting started](getting-started.md#shipping-your-game) lists the files that ship with every Windows game.

## Make the export

In a project made from the [template](../../templates/minimal_game), with a Teserra release that has `teserra_pack_assets()` (or a clone of Teserra, see the template's README):

```sh
cmake --workflow --preset export
```

builds an optimized game in `build/export/`. Next to `minimal_game` there is `assets.tpak`, the files of your `assets/` folder in one archive, and no `assets` folder. The build packs again only when an asset changes, is added or removed.

In your own `CMakeLists.txt` call `teserra_pack_assets(<target>)` instead of `teserra_copy_assets(<target>)` for the export ([reference](build-and-ci.md#using-teserra-in-your-game)); a development build keeps copying the folder, so a changed file shows at once and hot reload works.

## Nothing changes in the game

The game reads `assets://sprites/hero.png` the same way in both. At start the App mounts `<executable dir>/assets.tpak` as `assets://` when the file exists, and the `assets` folder otherwise ([mount points](../architecture/assets.md#mount-points-and-files)). So a folder you forgot to remove from an export never wins over the pack, and a development build needs no setting. The other way round, a pack left next to a development build hides your edits of the folder: the log warns when both are there.

## What goes in a pack

`teserra_pack` stores images (PNG, JPEG), audio (OGG, MP3, FLAC) and fonts as they are, since they are compressed already, and compresses the rest (JSON, maps, text) with LZ4 when that saves an eighth. A file whose sidecar (`<file>.tmeta`, or the older `<file>.asset.json`) has `"stream": true` stays stored too, so a streamed clip can be read in ranges. Sidecars are in the pack, because the loaders read them.

Look into a pack with the tool, which is built with Teserra ([pack tool](build-and-ci.md#pack-tool)):

```sh
teserra_pack list build/export/assets.tpak       # every entry, its sizes, codec and hash
teserra_pack verify build/export/assets.tpak     # read every entry and check its hash
teserra_pack extract build/export/assets.tpak out
```

A pack is a container, not protection: it is not encrypted or signed, and anyone can read or rewrite it with the tool.

## Mods

Whether players can change your game's files is your choice, `AppConfig::mods`:

```cpp
engine::App app{{.title = "Hunt", .mods = engine::ModPolicy::Enabled}};
```

- **`ModPolicy::Disabled`** (the default): the game reads `assets://` only from what it ships. Loose files next to the executable are never read, even if a player adds an `assets` folder.
- **`ModPolicy::Enabled`:** a `mods` folder next to the executable, when it exists, is read over the pack. A file in it replaces the pack's file of the same path, and a new path adds a file. Players copy files into the folder and need no tool. `engine://` is never modded, and a mod is only files: no code is loaded.

If you enable mods, tell players the paths: a replacement for `assets://sprites/hero.png` is `mods/sprites/hero.png`.

## The folder to ship

The executable, `assets.tpak`, the DLLs and runtime that [getting started](getting-started.md#shipping-your-game) lists, and the licenses. Test the folder on its own: copy it to another place, run the game from there, and check the log for errors.
