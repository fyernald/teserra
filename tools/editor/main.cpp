// The stock editor (ADR-0050, docs/architecture/editor.md): the editor's window with the engine's own
// components, for projects without code. A game builds an editor of its own the same way, with its components
// in the schema.

#include <teserra/editor/document.hpp>
#include <teserra/editor/editor_window.hpp>
#include <teserra/engine/app.hpp>
#include <teserra/platform/key.hpp>

#include <imgui.h>

using namespace teserra;

int main(int argc, char** argv) {
    engine::AppConfig config{
        .title = "Teserra Editor",
        .windowSize = {1600, 900},
        // The editor's window is ImGui, so the debug UI is always open, and its key goes to the editor.
        .debugUi = {.toggleKey = platform::Key::Unknown, .startOpen = true},
        .mounts = {{.scheme = "editor", .directory = "editor"}},
        .args = {.argc = argc, .argv = argv},
    };
    engine::App app(config);
    if (!app.isInitialized()) {
        return 1;
    }
    // While it is edited the scene stands still: its game time does not run (#1026 runs only what shows it).
    scene::Scene& edited = app.scenes().create("Edited");
    edited.time().setTimeScale(0.0F);
    editor::Document document(edited, app.sceneSchema(), {.assets = &app.assets()});

    editor::EditorWindow window;
    editor::addStandardActions(window, document);
    editor::addStandardPanels(window);
    ImGui::SetCurrentContext(app.debugUi().context());
    if (const Result<void> prepared = window.prepare(&app.mounts()); !prepared) {
        TESERRA_LOG_WARN(LogCategory::App, "The editor's font is not loaded: {}", prepared.error());
    }

    return app.run(edited, {.update = [&](engine::App& running, f32) { window.draw(document, &running); }});
}
