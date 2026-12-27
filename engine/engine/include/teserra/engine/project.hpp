#pragma once

// Projects (docs/architecture/editor.md#projects, docs/adr/0054-projects-and-the-player.md, #1025): a game
// made without code is a folder with a project file (`.tproject`), its assets and its scenes. The file says
// what the game is called, how its window opens, which scene it starts with and where its assets are; the
// player program runs it, and an export ships it with the player and its assets packed.
//
//   {"version": 1, "name": "Hunt", "window": {"size": [1280, 720]}, "firstScene":
//   "assets://levels/start.tscene"}
//
//   const Result<ProjectSettings> project = readProjectFile(fileSystem, "/home/me/hunt/hunt.tproject");
//   engine::App app(projectAppConfig(*project, "/home/me/hunt", fileSystem, {argc, argv}));

#include <teserra/core/math.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/engine/app.hpp>

#include <string>
#include <string_view>

namespace teserra::platform {
class FileSystem;
} // namespace teserra::platform

namespace teserra::engine {

/// The version of the project files written; files of another version are not read.
inline constexpr i64 kProjectFileVersion = 1;
/// The name of the project file an export puts beside the player, which the player reads when it is given
/// none.
inline constexpr std::string_view kExportedProjectFile = "game.tproject";

/// What a project file says.
struct ProjectSettings {
    /// The game's name: the window's title, and the name of an exported player.
    std::string name = "Game";
    /// The size of the window it opens with.
    UVec2 windowSize{1280U, 720U};
    /// Whether the window can be resized.
    bool resizable = true;
    /// The scene it starts with, by virtual path ("assets://levels/start.tscene"); empty for an empty scene.
    std::string firstScene{};
    /// The folder of the assets, relative to the project file: mounted as "assets://".
    std::string assets = "assets";
    /// The game's folder in the user's data directory, for saves ("user://"); empty for none.
    std::string userDataName{};

    /// Whether the two say the same.
    friend bool operator==(const ProjectSettings&, const ProjectSettings&) = default;
};

/// Reads a project file. Errors (InvalidData) name what is wrong: not JSON, another version, no name, a
/// window size of 0 or above 16384, a first scene that is not a virtual path, an assets folder that is
/// absolute or leaves the project's folder.
[[nodiscard]] Result<ProjectSettings> parseProject(std::string_view json);
/// The text of `project` as a project file.
[[nodiscard]] std::string writeProject(const ProjectSettings& project);
/// Reads the project file at `path` (a path of `fileSystem`).
[[nodiscard]] Result<ProjectSettings> readProjectFile(platform::FileSystem& fileSystem,
                                                      std::string_view path);

/// The settings of an App that runs `project` from the folder `directory` of `fileSystem` (the project file's
/// folder, or the export's): its title, window and user data, and "assets://" mounted to
/// `directory`/`assets` when that folder exists. In an export the folder is not there, so the App mounts
/// `assets.tpak` beside the player, as it does for every game.
[[nodiscard]] AppConfig projectAppConfig(const ProjectSettings& project, std::string_view directory,
                                         platform::FileSystem& fileSystem, CommandLine args = {});

} // namespace teserra::engine
