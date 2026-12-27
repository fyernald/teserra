# Exporting a game

An export is the folder you give to players: your executable, one pack file with all the assets, and what the executable needs to run. This guide shows how to make it from the editor or from the game template, and what a game decides about mods. The design is in [ADR-0035](../adr/0035-pack-files-and-mods.md); [getting started](getting-started.md#shipping-your-game) lists the files that ship with every Windows game.

## From the editor

A game made in the editor without code is a project folder with a `.tproject` file ([projects](../architecture/editor.md#projects)). Open it with `teserra_editor_app hunt.tproject` and choose File > Export game: `export/` beside the project holds the game's program (the player, named after the game), `game.tproject`, `assets.tpak` and the notices. Give that folder to players; the program runs the first scene from the pack. Try it before an export with `teserra_player hunt.tproject`.

## Make the export with CMake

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

## Shipping on Steam

The engine talks to Steam through its platform services ([ADR-0046](../adr/0046-platform-services.md), [platform-abstraction.md](../architecture/platform-abstraction.md#steam)). It never links Steam: the App loads the Steam API library when the library is next to the executable, so the same build runs with Steam and without it.

1. **Download the Steamworks SDK** from the Steamworks partner site and accept Valve's license. Keep it out of your repository.
2. **Copy its library next to the game** in your `CMakeLists.txt`, pointing at the SDK's folder (the one that holds `redistributable_bin`):

   ```cmake
   teserra_steam_library(my_game SDK_DIR "$ENV{STEAMWORKS_SDK}")
   ```

   It copies `steam_api64.dll` (Windows) or `libsteam_api.so` (Linux) next to the executable after each build.
3. **Give the App your app id** for development builds started outside Steam: `AppConfig::services.steamAppId = 480;` (480 is Valve's test app). No `steam_appid.txt` is needed, and a build that Steam starts gets the same id from the client.
4. **Achievements and stats**: enter them on the partner site, then list them with the same ids in a `.tachieve` file and name it in `AppConfig::services.achievementsFile` ([achievements](../architecture/platform-abstraction.md#achievements)). The debug UI's Services window shows them while you test.
5. **Cloud saves need no code.** `user://` is `%APPDATA%\<userDataName>` on Windows and `$XDG_DATA_HOME/<userDataName>` on Linux. On the partner site's Steam Cloud page, turn on Auto-Cloud with the root `WinAppDataRoaming` and the path `<userDataName>` for Windows, and `LinuxXdgDataHome` with the same path for Linux.
6. **Upload with steamcmd.** `teserra_steam_build_scripts(my_game APP_ID <app> DEPOT_ID <depot>)` writes `steam/app_build_<app>.vdf` and `steam/depot_build_<depot>.vdf` in the build directory. They upload the executable's folder, without debug symbols and logs:

   ```sh
   steamcmd +login <account> +run_app_build build/export/steam/app_build_<app>.vdf +quit
   ```

The overlay pauses the game while it is open (`ServicesSettings::pauseOnOverlay`). On a Steam Deck a text field that takes the focus opens Steam's on-screen keyboard. A game that starts without the library, or without the Steam client, logs it once and runs on.

## The folder to ship

The executable, `assets.tpak`, the DLLs and runtime that [getting started](getting-started.md#shipping-your-game) lists, and the licenses. Test the folder on its own: copy it to another place, run the game from there, and check the log for errors.
