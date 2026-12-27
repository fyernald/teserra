#pragma once

// Exporting a project (docs/architecture/editor.md#projects, docs/adr/0054-projects-and-the-player.md,
// #1025): the folder to give players. It holds the player program named after the game, the shared libraries
// beside the player, the project file as `game.tproject`, the assets packed into `assets.tpak` and the
// notices, and no editor code and no loose assets. The export is for the system the editor runs on.
//
//   const Result<ExportResult> made = exportProject(fileSystem, {.project = "/home/me/hunt/hunt.tproject",
//                                                                .player = playerPath,
//                                                                .output = "/home/me/hunt/export"});

#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace teserra::platform {
class FileSystem;
} // namespace teserra::platform

namespace teserra::engine {
struct ProjectSettings;
} // namespace teserra::engine

namespace teserra::editor {

class EditorWindow;

/// What exportProject() exports and where.
struct ExportOptions {
    /// The project file, a path of the file system.
    std::string project{};
    /// The player program to ship (teserra_player), a path of the file system. Shared libraries in its folder
    /// (`.dll`, `.so`) are shipped with it.
    std::string player{};
    /// The folder to write the export into; made when it does not exist. Files of an earlier export are
    /// replaced.
    std::string output{};
    /// Files shipped beside the game as they are: the engine's licence and third-party notices.
    std::vector<std::string> notices{};
};

/// What an export wrote.
struct ExportResult {
    /// The game's program in the export.
    std::string executable{};
    /// How many files went into the pack.
    usize packedFiles = 0;
    /// The size of the pack in bytes.
    usize packBytes = 0;
};

/// The name of the game's program for a game called `name`: its letters, digits, '-' and '_', with other
/// characters as '_', and "game" when none is left.
[[nodiscard]] std::string programName(std::string_view name);

/// Exports the project `options.project`: packs every file below its assets folder (hidden ones, starting
/// with '.', and editor files ending in `.autosave` or `.tmp` left out) as assets::packFiles() does, copies
/// the player as the game's program with the libraries beside it, writes the project file and copies the
/// notices.
///
/// Errors: those of reading the project and its files, of packing, and IoFailure when a file cannot be
/// written or copied.
[[nodiscard]] Result<ExportResult> exportProject(platform::FileSystem& fileSystem,
                                                 const ExportOptions& options);

/// The file of the file system that the "assets://" path `assetPath` of `project` names while the project is
/// edited from the folder `directory`: `<directory>/<assets folder>/<rest>`. Empty for a path of another
/// scheme.
[[nodiscard]] std::string projectFilePath(const engine::ProjectSettings& project, std::string_view directory,
                                          std::string_view assetPath);

/// Adds the action "file.export", "Export game...", to `window`'s File menu, before Quit: it exports with
/// `options` and logs where the game went, or why it did not. It is greyed out while the game plays and when
/// `options.project` is empty, as in an editor opened without a project. `fileSystem` must outlive `window`.
void addExportAction(EditorWindow& window, platform::FileSystem& fileSystem, ExportOptions options);

} // namespace teserra::editor
