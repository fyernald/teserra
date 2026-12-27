// The stock editor (ADR-0050, docs/architecture/editor.md): the editor's window with the engine's own
// components, for projects without code. A game builds an editor of its own the same way, with its components
// in the schema.

#include <teserra/core/log.hpp>
#include <teserra/editor/document.hpp>
#include <teserra/editor/editor_window.hpp>
#include <teserra/editor/file_prompts.hpp>
#include <teserra/editor/layout_file.hpp>
#include <teserra/editor/scene_files.hpp>
#include <teserra/editor/theme.hpp>
#include <teserra/engine/app.hpp>
#include <teserra/platform/file_system.hpp>
#include <teserra/platform/platform.hpp>

#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <system_error>

using namespace teserra;

int main(int argc, char** argv) { // NOLINT(bugprone-exception-escape)
    engine::AppConfig config{
        .title = "Teserra Editor",
        .windowSize = {1600, 900},
        .mounts = {{.scheme = "editor", .directory = "editor"}},
        .args = {.argc = argc, .argv = argv},
    };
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
    editor::addStandardPanels(window);
    window.addOverlay(prompts);
    // The panels open where the user left them, kept with the editor's settings.
    editor::LayoutFile layout(window, fileSystem, userData ? *userData + "/layout.json" : std::string{});
    layout.load();
    // The editor's fonts and pictures first, which its theme draws with.
    const editor::EditorAssets assets = editor::loadEditorAssets(app.assets(), app.device());
    window.build(windowScene, document,
                 {.white = assets.white, .theme = editor::loadEditorTheme(app.assets())});
    // `teserra_editor_app level.tscene` opens the scene, beside the engine's flags; otherwise the work of a
    // scene that never had a file is offered back if the editor stopped before it was saved.
    std::string_view opened;
    for (const std::string_view argument : std::span(argv, static_cast<usize>(argc)).subspan(1)) {
        if (argument.ends_with(".tscene")) {
            opened = argument;
        }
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
