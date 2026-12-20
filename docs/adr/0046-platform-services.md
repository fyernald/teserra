# ADR-0046: Platform services behind one interface, with Steam loaded at run time

- **Status:** Proposed
- **Date:** 2026-12-20
- **Related:** #608 (Steam integration through a platform services layer), #609 (Discord Rich Presence), #583 (input actions), #585 (packaging and export), #129 (editor), [ADR-0035 packs](0035-pack-files-and-mods.md), [ADR-0039 own file extensions](0039-own-file-extensions.md), [platform-abstraction.md](../architecture/platform-abstraction.md)

## Context

Most indie games ship on Steam, and each one wires the same things in by hand: the overlay, achievements, stats, cloud saves, rich presence and the Deck. #608 asks the engine to give them behind one interface, so that a game is written once and also runs without Steam; #609 asks for Discord's rich presence as a second implementation of the presence part of the same interface.

#608 leaves two decisions open before it can be planned:

- **How a build finds the Steamworks SDK.** The SDK may not be stored in the repository (its license is Valve's and each developer accepts it), and a project without Steam must build without it.
- **The shape of the services interface,** so that Discord and later other stores fit without changing what a game calls.

What the solution must do:

- Run the same executable with and without Steam: started by the Steam client it uses Steam; started from the build folder, on a machine without Steam or from another store, every call is a safe no-op (the second acceptance criterion of #608).
- Be testable in CI, where there is no Steam client and no SDK (the third criterion).
- Keep the layering: `platform` (layer 1) depends on `core` alone, so it cannot read JSON or know about scenes.
- Let a game unlock an achievement in one line, and let one presence call reach every service that shows presence.

## Decision (proposed)

### One interface in `platform`, several implementations

**`platform::Services`** (`<teserra/platform/services.hpp>`) is an abstract interface, like `FileSystem` and `Clock`: pure virtual functions and no data, as the coding standards ask. Its functions fall into small parts; an implementation answers a part its service lacks with a no-op or an empty query, so a store does not need every part:

| Part | Calls | Steam | Discord |
|---|---|---|---|
| Lifetime | `name()`, `status()` (`Offline`, `Connected`), `update()` once a frame | yes | yes |
| User | `user()`: display name and a stable id as text | yes | no |
| Achievements | `unlockAchievement(id)`, `clearAchievement(id)`, `isAchievementUnlocked(id)` | yes | no |
| Stats | `setStat(id, i32 / f32)`, `stat(id)`, `storeStats()` | yes | no |
| Presence | `setPresence(const Presence&)`, `clearPresence()` | yes | yes |
| Overlay and device | `isOverlayActive()`, `deviceKind()` (`Desktop`, `SteamDeck`), `showTextInput()` | yes | no |
| Events | `pollEvents(std::vector<ServiceEvent>&)`: overlay opened or closed, status changed | yes | yes |

- **Ids are the store's own strings** (`"ACH_FIRST_GOBLIN"`, `"stat_goblins"`), passed as `std::string_view`. The engine does not invent a second id space a game would have to map.
- **`Presence`** is one plain struct with what both stores show: `state`, `details`, start and end timestamps, a large and a small image key with their tooltips, and party size and maximum. Each service sends the fields it supports and drops the rest (Steam has no images; Discord has no Steam localization tokens).
- **Calls never fail loudly.** A part a service lacks does nothing; a query it cannot answer returns `std::nullopt`. A game never branches on which store it runs on, which is the point of the interface.
- **Not thread-safe:** the App calls it on the main thread, as the stores' own libraries expect.

Three implementations come with the engine:

- **`NullServices`**: the default. Status `Offline`, every call a no-op, every query empty.
- **`FakeServices`**: for tests and for running a game's achievement logic without a store. It keeps unlocked achievements, stats and the last presence in memory, records every call in order, and lets a test raise events (open the overlay).
- **`ServiceSet`**: a `Services` that holds several and forwards every call to each, so one `setPresence()` reaches Steam and Discord. A query returns the first answer that is not empty. The App always talks to a `ServiceSet`, so adding Discord changes no call site.

Store implementations, each in its own PR:

- **Steam** (`SteamServices`, below).
- **Discord** (#609): rich presence over Discord's local IPC (a named pipe on Windows, a Unix socket on Linux), written in the engine, so there is no SDK to install. It implements only the lifetime, presence and events parts.

### Steam is loaded at run time, not linked

**The engine never includes a Steamworks header and never links `steam_api`.** `SteamServices` opens the Steam API library with `DynamicLibrary` (`steam_api64.dll` on Windows, `libsteam_api.so` on Linux, next to the executable) and calls its **flat C interface** (`SteamAPI_InitFlat`, `SteamAPI_SteamUserStats_v012()`, `SteamAPI_ISteamUserStats_SetAchievement()` and so on), which Valve publishes for bindings in other languages and which needs no C++ ABI match.

- **The build never needs the SDK.** Every project builds the same, with no option to turn on, and CI tests the Steam path against a small fake library in the tests that exports the same functions (like the `DynamicLibrary` test fixture).
- **The developer ships the library.** A game that wants Steam copies `steam_api64.dll` or `libsteam_api.so` from the SDK it downloaded under Valve's license into its export; the export guide (#585) says how and the repository never stores it. With no library next to the executable, `SteamServices` is not created and the game runs on `NullServices`.
- **Interface versions are pinned in one table.** The flat accessors carry a version (`_v012`); the names the engine uses are listed once in `src/common/steam_api.hpp`, with the SDK version they were checked against. A library without one of them (much older or newer) is logged once and treated as no Steam, not as a crash.
- **Callbacks use manual dispatch.** `update()` calls `SteamAPI_ManualDispatch_RunFrame` and reads the callbacks it needs (overlay activated, user stats received and stored), so there is no C++ callback class to register and no static object in the engine.
- **Initialization fails soft.** If the Steam client is not running, the user does not own the app or `SteamAPI_InitFlat` reports an error, the error text is logged once and the game runs on `NullServices`.
- **The app id:** `AppConfig::steamAppId`. In a development build the App sets the `SteamAppId` environment variable of its own process before it initializes the library, which Steam reads in place of a `steam_appid.txt`, so no such file is needed in the working folder; an exported build leaves it to the Steam client that started the game, and the export never includes a `steam_appid.txt`.

### What the engine does around the interface (layer 7)

The parts that need JSON, the ECS or the debug UI live in `engine` and `debug_ui`, not in `platform`:

- **`engine::App::services()`** returns the App's `ServiceSet`; each scene gets it as a resource like `Input`, so systems unlock achievements without reaching for the App.
- **An achievements file, `.tachieve`** (JSON inside, ADR-0039), lists the game's achievements and stats with their store ids, display names and descriptions, and optional unlock rules: an achievement unlocked when a stat reaches a value. The App loads it from `AppConfig::achievementsFile`; the debug UI lists it with each entry's state; the editor (#129) edits it. Unlocks by rule happen in the engine, so a game that counts goblins only sets the stat.
- **The overlay pauses the game.** When a service reports that its overlay opened, the App sets the time scale of the running scene to 0 and releases held input, and restores both when it closes, unless the game turns this off in `AppConfig`.
- **Cloud saves need no code.** `user://` is `%APPDATA%\<name>` on Windows and `$XDG_DATA_HOME/<name>` on Linux, which are the roots that Steam Auto-Cloud syncs (set up on the Steamworks partner site). The engine adds no cloud file API in 1.0; the guide says which roots and patterns to enter.
- **Steam Input glyphs** come later, as a part of the interface that `InputActions::describe()` (#583) asks first.

### Order of work

1. The interface, `NullServices`, `FakeServices` and `ServiceSet` in `platform`, with tests.
2. `SteamServices` with its flat-API table and the fake library for its tests.
3. The App: `services()`, the scene resource, the `.tachieve` file and its unlock rules, overlay pause, a Services window in the debug UI.
4. Discord presence over IPC (#609).
5. Steam Deck text input and UI scaling, input glyphs, the export's depot scripts and the editor's settings panel (#129).

## Alternatives considered

| Option | Why not |
|---|---|
| **Link the Steamworks SDK at build time, behind a CMake option** | The usual way, and the C++ API is nicer to call. But the executable then fails to start where `steam_api64.dll` is missing, so "the same build without Steam runs" needs two builds; CI cannot test the Steam path without the SDK; and every developer who turns the option on needs the SDK set up before the project configures. |
| **Steamworks.NET-style generated bindings of the whole flat API** | Complete, but thousands of functions the engine does not use, regenerated for every SDK version. The engine needs a few dozen, listed in one table. |
| **One interface per service kind (`Achievements`, `Presence`, `CloudStorage`)** | Finer, and closer to interface segregation, but a game would hold several objects and the App would have to know which service implements which part, and register each part with the set. One interface costs a store a few one-line no-ops for the parts it lacks (Discord about ten) and keeps one object to call. |
| **A cloud storage API (`cloudWrite`, `cloudRead`)** | Steam's Remote Storage needs code in every game and its own conflict handling; Auto-Cloud syncs the save folder that `user://` already is. A store without folder sync can add the calls later as a new part. |
| **The official Discord Game SDK** | Another closed library to ship, deprecated by Discord in favor of the Social SDK; rich presence alone is a few JSON messages over a local socket (#609). |
| **Leave it to games** | What happens today: every game wires Steam in by hand, and none of them can be tested in CI. |

## Consequences

**Positive**

- One executable for every store and for none; a missing library or client is a log line, not a crash.
- No SDK in the repository, in CI or in a project that does not use Steam.
- Games and tests run achievement and presence logic against `FakeServices` without any store.
- Discord, and later another store, are new implementations, not new calls.

**Negative / costs**

- The flat API is called through function pointers whose types the compiler does not check against Valve's headers; a wrong signature is undefined behavior. The table is small, written against one SDK version, and tested against the fake library, which checks the arguments it receives.
- A new Steamworks feature needs its functions added to the table by hand.
- The developer must remember to copy the Steam library into the export; the export guide and a log line at startup ("no Steam library next to the executable") cover it.

## Revisit if

- Valve removes or renames the flat interface, or stops shipping `SteamAPI_InitFlat`.
- A store needs code to run before the window is created (some consoles do): the interface then needs a step in `Platform::create()`.
- Games ask for Workshop or matchmaking, which #608 leaves out of 1.0.
