// The project's settings (#1032): the window opened from the top toolbar shows the project file's settings,
// Apply writes them as one step of the history that Undo takes back, a wrong setting is named and nothing
// changes, and an editor without a project offers none.

#include <teserra/editor/project_settings.hpp>

#include <teserra/assets/mount_table.hpp>
#include <teserra/editor/document.hpp>
#include <teserra/editor/editor_window.hpp>
#include <teserra/engine/project.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/ui_widgets.hpp>
#include <teserra/test/memory_file_system.hpp>

#include "editor_test_scene.hpp"
#include "window_frames.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

using namespace teserra;
using namespace teserra::editor;
using teserra::editor::test::redo;
using teserra::editor::test::undo;
using teserra::editor::test::WindowFrames;

namespace {

constexpr std::string_view kProject = R"({"version": 1, "name": "Hunt", "window": {"size": [800, 600]},
    "firstScene": "assets://cave.tscene", "assets": "content"})";

struct Settings {
    Settings() {
        files.addTextFile("/game/hunt.tproject", kProject);
        REQUIRE(mounts.mount("project", "/game"));
        addStandardActions(window, document);
        addProjectSettingsAction(window, settings);
        window.addOverlay(settings);
        frames.build(window, document);
    }

    [[nodiscard]] engine::ProjectSettings onDisk() {
        const Result<std::vector<std::byte>> bytes = mounts.readFile("project://hunt.tproject");
        REQUIRE(bytes.has_value());
        const Result<engine::ProjectSettings> project = engine::parseProject(
            std::string_view(reinterpret_cast<const char*>(bytes->data()), bytes->size())); // NOLINT
        REQUIRE(project.has_value());
        return project.value_or(engine::ProjectSettings{});
    }
    [[nodiscard]] std::string& text(ecs::Entity field) {
        return frames.scene.world().get<scene::UiTextInput>(field).text;
    }

    teserra::test::MemoryFileSystem files{"/game"};
    assets::MountTable mounts{files};
    scene::Scene edited{"Edited"};
    scene::SceneSchema schema = scene::SceneSchema::builtIn();
    Document document{edited, schema, {.files = &mounts}};
    ProjectSettingsWindow settings{"project://hunt.tproject"};
    WindowFrames frames;
    EditorWindow window;
};

} // namespace

TEST_CASE("ProjectSettingsWindow: the file's settings, applied as one step that undoes",
          "[editor][project][window]") {
    Settings fixture;
    WindowFrames& frames = fixture.frames;
    ProjectSettingsWindow& settings = fixture.settings;
    // On the top toolbar and in the Edit menu.
    const auto& mode = fixture.window.toolbars();
    CHECK(std::ranges::any_of(mode, [](const Toolbar& bar) {
        return std::ranges::find(bar.items, std::string("project.settings")) != bar.items.end();
    }));
    CHECK_FALSE(frames.shows(settings.dialog()));
    REQUIRE(fixture.window.actions().run("project.settings"));
    frames.settle();
    REQUIRE(frames.shows(settings.dialog()));
    CHECK(fixture.text(settings.nameField()) == "Hunt");
    CHECK(frames.scene.world().get<scene::UiNumberField>(settings.widthField()).value == 800.0);
    CHECK(fixture.text(settings.firstSceneField()) == "assets://cave.tscene");

    frames.click(settings.nameField());
    frames.retype("Hunt the Wumpus");
    frames.click(settings.widthField());
    frames.retype("1024");
    frames.click(settings.resizableCheck());
    frames.click(settings.applyButton());
    CHECK(frames.textOf(settings.statusText()) == "Saved to the project file.");
    engine::ProjectSettings saved = fixture.onDisk();
    CHECK(saved.name == "Hunt the Wumpus");
    CHECK(saved.windowSize == UVec2{1024U, 600U});
    CHECK_FALSE(saved.resizable);
    CHECK(saved.assets == "content"); // what the window does not show stays
    CHECK(fixture.document.history().size() == 1);

    // Undo writes the file back, and the open window shows it.
    REQUIRE(undo(fixture.document));
    frames.settle();
    CHECK(fixture.onDisk().name == "Hunt");
    CHECK(fixture.text(settings.nameField()) == "Hunt");
    REQUIRE(redo(fixture.document));
    frames.settle();
    CHECK(fixture.onDisk().name == "Hunt the Wumpus");

    // A first scene outside the assets is named, and the file stays as it was.
    frames.click(settings.firstSceneField());
    frames.retype("levels/cave.tscene");
    frames.click(settings.applyButton());
    CHECK(frames.textOf(settings.statusText()).starts_with("Not saved:"));
    CHECK(fixture.onDisk().firstScene == "assets://cave.tscene");
    CHECK(fixture.document.history().size() == 1);

    frames.click(settings.closeButton());
    CHECK_FALSE(frames.shows(settings.dialog()));
    CHECK_FALSE(settings.isOpen());
}

TEST_CASE("ProjectSettingsWindow: no project, no settings to open", "[editor][project][window]") {
    scene::Scene edited{"Edited"};
    const scene::SceneSchema schema = scene::SceneSchema::builtIn();
    Document document{edited, schema};
    ProjectSettingsWindow settings{""};
    EditorWindow window;
    addStandardActions(window, document);
    addProjectSettingsAction(window, settings);
    CHECK_FALSE(window.actions().canRun("project.settings"));
    settings.open();
    CHECK_FALSE(settings.isOpen());
}
