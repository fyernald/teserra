// The stock editor (ADR-0050, docs/architecture/editor.md): the editor's window with the engine's own
// components, for projects without code. A game builds an editor of its own the same way, with its components
// in the schema.

#include <teserra/core/log.hpp>
#include <teserra/editor/document.hpp>
#include <teserra/editor/editor_window.hpp>
#include <teserra/editor/file_prompts.hpp>
#include <teserra/editor/layout_file.hpp>
#include <teserra/editor/project_export.hpp>
#include <teserra/editor/project_settings.hpp>
#include <teserra/editor/scene_files.hpp>
#include <teserra/editor/theme.hpp>
#include <teserra/engine/app.hpp>
#include <teserra/engine/project.hpp>
#include <teserra/platform/file_system.hpp>
#include <teserra/platform/platform.hpp>

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>

using namespace teserra;

namespace {

// The folder of `path`: what comes before its last separator, or "." for a bare name.
std::string folderOf(std::string_view path) {
    const usize slash = path.find_last_of("/\\");
    return slash == std::string_view::npos ? std::string(".") : std::string(path.substr(0, slash));
}

} // namespace

int main(int argc, char** argv) { // NOLINT(bugprone-exception-escape)
    // `teserra_editor_app game.tproject` edits a project (docs/architecture/editor.md#projects): its assets
    // folder is "assets://" and its first scene opens; `teserra_editor_app level.tscene` opens a scene.
    const std::span arguments = std::span(argv, static_cast<usize>(argc)).subspan(1);
    std::string projectPath;
    std::string_view opened;
    for (const std::string_view argument : arguments) {
        if (argument.ends_with(".tproject")) {
            projectPath = std::string(argument);
        } else if (argument.ends_with(".tscene")) {
            opened = argument;
        }
    }
    platform::NativeFileSystem projectFiles;
    std::optional<engine::ProjectSettings> project;
    if (!projectPath.empty()) {
        Result<engine::ProjectSettings> read = engine::readProjectFile(projectFiles, projectPath);
        if (!read) {
            TESERRA_LOG_ERROR(LogCategory::App, "The project was not opened: {}", read.error());
            return 1;
        }
        project = std::move(*read);
    }
    const std::string projectFolder = folderOf(projectPath);

    engine::AppConfig config{
        .title = project ? "Teserra Editor - " + project->name : std::string("Teserra Editor"),
        .windowSize = {1600, 900},
        .mounts = {{.scheme = "editor", .directory = "editor"}},
        .args = {.argc = argc, .argv = argv},
    };
    // The project file is edited through "project://" as one of its files, so its edits are steps of the
    // history (ADR-0053).
    std::string projectFile;
    if (project) {
        config.mounts.push_back({.scheme = "assets", .directory = projectFolder + "/" + project->assets});
        config.mounts.push_back({.scheme = "project", .directory = projectFolder});
        projectFile = "project://" + projectPath.substr(projectPath.find_last_of("/\\") + 1);
    }
    engine::App app(config);
    if (!app.isInitialized()) {
        return 1;
    }
    // The editor's window is a scene of its own, drawn with the engine's UI (ADR-0051); the scene being
    // edited shows in its viewport, standing still: its game time does not run (#1026 runs only what shows
    // it).
    scene::Scene& windowScene = app.scenes().create("Editor");
    scene::Scene& edited = app.scenes().create("Edited");
    edited.time().setTimeScale(0.0F);
    editor::Document document(edited, app.sceneSchema(), {.assets = &app.assets(), .files = &app.mounts()});

    // A scene without a file is autosaved with the editor's settings; one with a file, next to it.
    platform::FileSystem& fileSystem = app.platform().fileSystem();
    const Result<std::string> userData = fileSystem.userDataDirectory("Teserra Editor");
    editor::SceneFiles files(
        document, fileSystem,
        {.untitledPath = userData ? *userData + "/untitled.tscene.autosave" : std::string{}});
    std::error_code noDirectory;
    const std::u8string here = std::filesystem::current_path(noDirectory).generic_u8string();
    editor::FilePrompts prompts(files, std::string(here.begin(), here.end()));

    editor::EditorWindow window;
    editor::addStandardActions(window, document);
    editor::addFileActions(window, prompts);
    editor::ProjectSettingsWindow projectSettings(projectFile);
    editor::addProjectSettingsAction(window, projectSettings);
    // The game's export goes to `export/` beside the project, with the player and the notices the editor
    // ships with (ADR-0054).
    const Result<std::string> editorFolder = fileSystem.executableDirectory();
    const std::string shipped = editorFolder ? *editorFolder : std::string(".");
#if defined(_WIN32)
    const std::string player = shipped + "/teserra_player.exe";
#else
    const std::string player = shipped + "/teserra_player";
#endif
    editor::addExportAction(window, fileSystem,
                            {.project = projectPath,
                             .player = player,
                             .output = projectFolder + "/export",
                             .notices = {shipped + "/LICENSE", shipped + "/THIRD_PARTY_NOTICES.md"}});
    editor::addStandardPanels(window);
    window.addOverlay(prompts);
    window.addOverlay(projectSettings);
    // The panels open where the user left them, kept with the editor's settings.
    editor::LayoutFile layout(window, fileSystem, userData ? *userData + "/layout.json" : std::string{});
    layout.load();
    // The editor's fonts and pictures first, which its theme draws with.
    const editor::EditorAssets assets = editor::loadEditorAssets(app.assets(), app.device());
    std::string firstScene;
    window.build(windowScene, document,
                 {.white = assets.white, .theme = editor::loadEditorTheme(app.assets())});
    // A scene named on the command line opens, else the project's first scene; otherwise the work of a scene
    // that never had a file is offered back if the editor stopped before it was saved.
    if (opened.empty() && project && !project->firstScene.empty()) {
        firstScene = editor::projectFilePath(*project, projectFolder, project->firstScene);
        opened = firstScene;
    }
    if (!opened.empty()) {
        prompts.openScene(std::string(opened));
    } else {
        prompts.offerUntitledRecovery();
    }

    const int exitCode = app.run(
        windowScene,
        {.update =
             [&](engine::App& running, f32) {
                 window.update(document, running.windowInput(), &running);
                 if (const Result<bool> saved = layout.saveIfChanged(); !saved) {
                     TESERRA_LOG_WARN(LogCategory::App, "The layout was not saved: {}", saved.error());
                 }
             },
         .onCloseRequest = [&prompts](engine::App& running) { return prompts.requestQuit(running); }});
    if (const Result<void> saved = layout.save(); !saved) {
        TESERRA_LOG_WARN(LogCategory::App, "The layout was not saved: {}", saved.error());
    }
    return exitCode;
}
