// The player (docs/adr/0054-projects-and-the-player.md, #1025): runs a game made in the editor, with no code
// of its own. `teserra_player path/to/game.tproject` runs a project from its folder; with no project named it
// runs the `game.tproject` beside it, which is how an export starts.

#include <teserra/core/log.hpp>
#include <teserra/engine/app.hpp>
#include <teserra/engine/project.hpp>
#include <teserra/platform/file_system.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/scene_file.hpp>

#include <span>
#include <string>
#include <string_view>

using namespace teserra;

namespace {

// The folder of `path`: what comes before its last separator, or "." for a bare name.
std::string folderOf(std::string_view path) {
    const usize slash = path.find_last_of("/\\");
    return slash == std::string_view::npos ? std::string(".") : std::string(path.substr(0, slash));
}

} // namespace

int main(int argc, char** argv) { // NOLINT(bugprone-exception-escape)
    platform::NativeFileSystem fileSystem;
    std::string path;
    for (const std::string_view argument : std::span(argv, static_cast<usize>(argc)).subspan(1)) {
        if (argument.ends_with(".tproject")) {
            path = std::string(argument);
        }
    }
    if (path.empty()) {
        const Result<std::string> here = fileSystem.executableDirectory();
        if (!here) {
            TESERRA_LOG_ERROR(LogCategory::App, "The player's folder is not known: {}", here.error());
            return 1;
        }
        path = *here + "/" + std::string(engine::kExportedProjectFile);
    }
    const Result<engine::ProjectSettings> project = engine::readProjectFile(fileSystem, path);
    if (!project) {
        TESERRA_LOG_ERROR(LogCategory::App, "No game to play: {}", project.error());
        return 1;
    }
    engine::App app(
        engine::projectAppConfig(*project, folderOf(path), fileSystem, {.argc = argc, .argv = argv}));
    if (!app.isInitialized()) {
        return 1;
    }
    scene::Scene& game = app.scenes().create(project->name);
    if (!project->firstScene.empty()) {
        const assets::Asset<scene::SceneFile> file = app.assets().load<scene::SceneFile>(project->firstScene);
        if (!file.isLoaded()) {
            TESERRA_LOG_ERROR(LogCategory::App, "The first scene '{}' does not load", project->firstScene);
            return 1;
        }
        Result<scene::SceneLoad> loaded =
            scene::readScene(game.world(), app.sceneSchema(), file.get().json, {.assets = &app.assets()});
        if (!loaded) {
            TESERRA_LOG_ERROR(LogCategory::App, "The first scene '{}' does not read: {}", project->firstScene,
                              loaded.error());
            return 1;
        }
        // A scene changed in the editor while the game runs is read again, with hot reload on.
        app.watchSceneFile(game, project->firstScene, std::move(*loaded));
    }
    return app.run(game);
}
