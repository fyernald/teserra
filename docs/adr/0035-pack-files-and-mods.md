# ADR-0035: Assets shipped in own pack files, with mods as an opt-in folder

- **Status:** Proposed
- **Date:** 2026-12-15
- **Related:** #585 (packaging and export), #607 (asset pipeline), #612 (async loading), #556 (release symbols), [ADR-0015 platform abstraction](0015-windows-first-platform-abstraction.md), [ADR-0016 error handling](0016-error-handling-policy.md), [ADR-0027 audio](0027-audio-miniaudio.md), [assets.md](../architecture/assets.md#mount-points-and-files)

## Context

A game reads its files through mount points: `assets://` and `engine://` map to directories next to the executable, and every loader receives bytes from `MountTable::readFile()`, never a path. Shipping a game (#585) needs those files in a few archives instead of a folder of thousands of loose files, which open slowly on Windows, are easy to break by accident and cannot be compressed. #585 leaves two decisions open: the format of the archive, and whether an exported game may still read loose files for modding.

What the format must do:

- Be read through the existing mount points, so no loader changes and the same game code runs from a folder in development and from archives in an export.
- Give random access by virtual path without reading the whole archive, and leave already compressed files (PNG, OGG) as they are, so a streamed clip ([ADR-0027](0027-audio-miniaudio.md)) can later read ranges of its file straight from the archive instead of from memory.
- Be written at build time on Windows and Linux by a tool the engine builds, with the same output for the same input, so the asset pipeline (#607) can cache it.
- Need nothing on the player's machine.

Some games want players to change their files and some do not, so modding is the game's choice, not the engine's.

## Decision (proposed)

### The pack file

- **An own format, `*.tpak`**, little-endian, versioned. A fixed header (magic `TPAK`, a format version, the entry count, and the offset and size of the table of contents), the file data, then the table of contents at the end, so the writer streams the data in one pass.
- **The table of contents** lists every entry by its relative path under the mount (normalized as `MountTable` normalizes virtual paths: `/` separators, no empty, `.` or `..` components), sorted by bytes, so a lookup is a binary search over a table read once when the pack is mounted. Each entry has its offset, its size, its stored size, its codec and a 64-bit content hash (FNV-1a, the function `AssetId` already uses).
- **Codecs per entry:** stored, or an LZ4 block. The writer compresses an entry only when that makes it at least an eighth smaller, and always stores files that are compressed already (PNG, OGG, fonts) and files whose sidecar marks them as streamed. Entry data starts on 16-byte boundaries, so a stored entry can later be mapped into memory as it is.
- **One pack per mount:** an export has `assets.tpak` for `assets://` and `engine.tpak` for `engine://` next to the executable. `user://` stays a writable directory.
- **Errors** follow [ADR-0016](0016-error-handling-policy.md): a wrong magic, an unknown format version, a table that points outside the file or an entry that does not decompress to its size is `InvalidData` naming the pack and, where there is one, the entry. Debug builds check an entry's hash when they read it; release builds check it only with the tool's `verify` command.
- **The pack is not encrypted or signed.** It is a container, not protection: anyone can read or rewrite it with the tool. Hiding assets is out of scope.

### Reading packs

- **`platform::FileSystem` gains an open file for reading** (`openRead(path)`, giving an object with `size()` and `read(offset, bytes)`), so a pack reads one entry without reading the whole archive. A pack keeps its file open while it is mounted.
- **A mount has an ordered list of sources**, each a directory or a pack. `readFile()` and `stamp()` look through the sources from the last one mounted to the first and take the first that has the path; `writeFile()` writes only to a directory source. An entry's stamp is the pack's own stamp with the entry's size, so hot reload, which an export does not use, still sees a changed pack.
- **The App mounts packs by itself:** at start, if `<executable dir>/assets.tpak` exists it is the source of `assets://`, otherwise the `assets` directory is, as today; the same for `engine://`. `AppConfig::mounts` can still name a directory or a pack for any scheme. So a development build and an export run the same code.

### Mods

- **Two choices for a game, `AppConfig::mods`:** `ModPolicy::Disabled` (the default) or `ModPolicy::Enabled`.
- **Disabled:** an export reads `assets://` only from its pack. Loose files next to the executable are never read, even if a player adds an `assets` folder.
- **Enabled:** `<executable dir>/mods/` is mounted over the pack as a second source of `assets://`, if it exists. A file there replaces the pack's file of the same path, and a new path adds a file. Players need no tool: they copy files into the folder. `engine://` is never modded, because the engine's own shaders and fonts must match the engine binary.
- A mod changes only files: no code is loaded. Scripting is a separate decision ([ADR-0014](0014-scripting-deferred.md)).

### Writing packs

- **A command-line tool, `teserra_pack`**, built with the engine like `teserra_shaderc` and `teserra_fontc`: `create <dir> <out.tpak>`, `list`, `extract` and `verify`. Its output depends only on the files and their sidecars: no timestamps, a fixed order and fixed compression settings.
- **A CMake function, `teserra_pack_assets(target)`**, next to `teserra_copy_assets()`, packs a target's assets as a build step of the export (#585's release target), so a game makes its export with one command.
- **LZ4** (BSD-2-Clause) comes from vcpkg, in the `engine` feature, linked privately by the assets module and the tool, with its notice in `THIRD_PARTY_NOTICES.md`.

## Alternatives considered

| Option | Why not (or why not now) |
|---|---|
| **ZIP (stored or deflate)** | Any archive tool opens it and Python writes it, but deflate decodes several times slower than LZ4, the format carries a long tail of cases a reader must reject (ZIP64, encryption, data descriptors, duplicate names), and an own table of contents is a few hundred lines that the engine controls entirely. |
| **Zstandard instead of LZ4** | Better compression, but a larger library and slower decoding. Most of a 2D game's bytes are PNG and OGG, which are stored either way, so the ratio matters little. A codec id in each entry lets zstd be added later without a new format version. |
| **No archive, loose files in the export** | No work, but slow to open on Windows, nothing compressed, and #585 asks for an exported game that reads its assets from a pack. |
| **Loose files only in development builds** | Simple, but leaves no way for a game that wants mods to have them. |
| **Mods as extra packs** | One reader for everything, but players would need the pack tool to make a mod; a folder of files is what modders expect. The ordered sources allow mod packs later. |
| **Encrypting or signing the pack** | Gives no real protection, since the key ships with the game, and costs every read. |

## Consequences

**Positive**
- An export is an executable, two pack files and the licenses: few files, smaller, and quick to open.
- Loaders and game code do not change; development reads folders and an export reads packs through the same mounts.
- Each game decides about mods with one setting, and an enabled game needs no tool on the players' side.
- Ordered sources per mount make later patches and mod packs a matter of mounting one more source.

**Negative / costs**
- A format and a tool of our own to keep working, with no standard tool to look inside a pack: `teserra_pack list` and `extract` have to be good enough for that.
- A new dependency (LZ4) with a vcpkg port on Windows and Linux.
- `platform::FileSystem` and `MountTable` change their interfaces (an open file, several sources per scheme), which the tests' fake file systems have to follow.
- `ModPolicy::Disabled` only stops the engine from reading loose files; it does not stop a player from rewriting the pack.

**Follow-up work**
- The break-down of #585: the file format and its reader with tests, the `FileSystem` open file, ordered mount sources, the `teserra_pack` tool, `teserra_pack_assets()`, `AppConfig::mods`, the export target of the game template on Windows and Linux in CI, and the export guide.
- assets.md (mount points), platform-abstraction.md (the open file), build-and-ci.md and `THIRD_PARTY_NOTICES.md` describe the result.
- Streaming clips from the pack instead of from memory (ADR-0027's "Revisit if").
- The asset pipeline (#607) feeds `teserra_pack` its cooked files.

## Revisit if

- Loading a scene from packs is not faster than from loose files on the reference machines, or pack sizes are a problem for a shipped game (then zstd for large text and data files).
- Players of a game with mods enabled ask for mods as single files, or a game needs patches (then mod and patch packs as extra sources).
- A store or console requires its own archive or signing format.
