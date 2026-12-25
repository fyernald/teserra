// The editor's window (#1022), drawn in an ImGui context without a window or a GPU: the actions that menus
// and toolbars run, the theme in ImGui's style, the default layout that docks every panel where the design
// has it, and the camera of the viewport.

#include <teserra/debug_ui/debug_ui.hpp>
#include <teserra/editor/document.hpp>
#include <teserra/editor/editor_window.hpp>
#include <teserra/editor/file_prompts.hpp>
#include <teserra/editor/panels/viewport.hpp>
#include <teserra/editor/scene_files.hpp>
#include <teserra/test/memory_file_system.hpp>

#include "editor_test_scene.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <memory>
#include <span>
#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::editor;
using teserra::editor::test::RoomDocument;

namespace {

// An ImGui context of the debug UI, current while the fixture lives, that draws `window` a frame at a time.
struct Frames {
    Frames() {
        Result<std::unique_ptr<debugui::DebugUi>> created = debugui::DebugUi::create();
        REQUIRE(created.has_value());
        ui = std::move(*created);
        ImGui::SetCurrentContext(ui->context());
    }
    ~Frames() { ImGui::SetCurrentContext(nullptr); }
    Frames(const Frames&) = delete;
    Frames& operator=(const Frames&) = delete;
    Frames(Frames&&) = delete;
    Frames& operator=(Frames&&) = delete;

    void frame(EditorWindow& window, Document& document) {
        if (!prepared) {
            REQUIRE(window.prepare(nullptr).has_value());
            prepared = true;
        }
        ui->beginFrame({1600.0F, 900.0F}, {1.0F, 1.0F}, 1.0F / 60.0F);
        window.draw(document);
        ui->endFrame();
    }

    std::unique_ptr<debugui::DebugUi> ui;
    bool prepared = false;
};

std::string textOf(teserra::test::MemoryFileSystem& files, const std::string& path) {
    const Result<std::vector<std::byte>> bytes = files.readFile(path);
    REQUIRE(bytes.has_value());
    std::string text;
    for (const std::byte byte : *bytes) {
        text.push_back(static_cast<char>(byte));
    }
    return text;
}

// Whether the window `title` was drawn in the last frame.
bool drawn(const char* title) {
    const ImGuiWindow* window = ImGui::FindWindowByName(title);
    return window != nullptr && window->Active;
}

} // namespace

TEST_CASE("Actions: found by id, run only while enabled, with their shortcut's text", "[editor][window]") {
    Actions actions;
    int runs = 0;
    bool enabled = false;
    actions.add({.id = "test.run",
                 .label = "Run",
                 .shortcut = {.key = ImGuiKey_S, .ctrl = true, .shift = true},
                 .run = [&] { ++runs; },
                 .enabled = [&] { return enabled; }});
    REQUIRE(actions.find("test.run") != nullptr);
    CHECK(actions.find("test.none") == nullptr);
    CHECK_FALSE(actions.run("test.run"));
    enabled = true;
    CHECK(actions.run("test.run"));
    CHECK_FALSE(actions.run("test.none"));
    CHECK(runs == 1);
    Frames frames; // key names come from ImGui
    CHECK(shortcutText(actions.find("test.run")->shortcut) == "Ctrl+Shift+S");
    CHECK(shortcutText({}).empty());
}

TEST_CASE("EditorWindow: the default layout docks every panel where the design has it", "[editor][window]") {
    RoomDocument room;
    Frames frames;
    EditorWindow window;
    addStandardActions(window, room.document);
    addStandardPanels(window);
    for (int frame = 0; frame < 3; ++frame) {
        frames.frame(window, room.document);
    }
    for (const char* title : {"Outliner", "Viewport", "Inspector", "Console"}) {
        const ImGuiWindow* panel = ImGui::FindWindowByName(title);
        REQUIRE(panel != nullptr);
        CHECK(panel->DockNode != nullptr);
    }
    const ImGuiWindow* outliner = ImGui::FindWindowByName("Outliner");
    const ImGuiWindow* viewport = ImGui::FindWindowByName("Viewport");
    const ImGuiWindow* inspector = ImGui::FindWindowByName("Inspector");
    const ImGuiWindow* console = ImGui::FindWindowByName("Console");
    CHECK(outliner->Pos.x < viewport->Pos.x);
    CHECK(viewport->Pos.x < inspector->Pos.x);
    CHECK(console->Pos.y > viewport->Pos.y);
    CHECK(console->Pos.x == Catch::Approx(viewport->Pos.x));

    // Closed in the Window menu, a panel is drawn no more; the layout as text brings it back where it was.
    const std::string layout = window.saveLayout();
    CHECK(layout.find("[Docking]") != std::string::npos);
    window.findPanel("Console")->setOpen(false);
    frames.frame(window, room.document);
    CHECK_FALSE(ImGui::FindWindowByName("Console")->Active);
}

TEST_CASE("EditorWindow: the theme fills ImGui's style", "[editor][window]") {
    RoomDocument room;
    Frames frames;
    Theme theme = Theme::dark();
    theme.colors.accent = Color{.r = 0.1F, .g = 0.2F, .b = 0.3F, .a = 1.0F};
    theme.metrics.rounding = 7.0F;
    EditorWindow window(theme);
    frames.frame(window, room.document);
    const ImGuiStyle& style = ImGui::GetStyle();
    CHECK(style.Colors[ImGuiCol_CheckMark].x == Catch::Approx(0.1F));
    CHECK(style.Colors[ImGuiCol_CheckMark].z == Catch::Approx(0.3F));
    CHECK(style.FrameRounding == Catch::Approx(7.0F));
    CHECK(window.theme().name == "Dark");

    theme.metrics.rounding = 2.0F;
    window.setTheme(theme);
    frames.frame(window, room.document);
    CHECK(ImGui::GetStyle().FrameRounding == Catch::Approx(2.0F));
}

TEST_CASE("EditorWindow: the standard actions edit the document and follow its state", "[editor][window]") {
    RoomDocument room;
    Frames frames;
    EditorWindow window;
    addStandardActions(window, room.document);
    Actions& actions = window.actions();
    CHECK_FALSE(actions.canRun("edit.undo"));
    CHECK_FALSE(actions.canRun("edit.delete")); // nothing selected
    CHECK(actions.run("create.entity"));
    REQUIRE(room.document.selection().size() == 1);
    CHECK(actions.canRun("edit.undo"));
    CHECK(actions.run("edit.duplicate"));
    CHECK(actions.run("edit.delete"));
    CHECK(room.document.history().size() == 3);
    CHECK(actions.run("edit.undo"));
    CHECK(actions.canRun("edit.redo"));
    CHECK(actions.run("edit.selectAll"));
    CHECK(room.document.selection().size() == 8); // the six of the room, the new entity and its copy
    CHECK(EditorWindow::documentStatus(room.document) == "room.tscene, not saved");
    room.document.markSaved();
    CHECK(EditorWindow::documentStatus(room.document) == "room.tscene saved");
}

TEST_CASE("addViewportActions: the tools on Q, W, E and R, on the main toolbar", "[editor][window]") {
    RoomDocument room;
    Frames frames;
    EditorWindow window;
    addStandardActions(window, room.document);
    addStandardPanels(window);
    auto* viewport = dynamic_cast<ViewportPanel*>(window.findPanel("Viewport"));
    REQUIRE(viewport != nullptr);
    CHECK(viewport->tool() == ViewTool::Move);
    CHECK(window.actions().run("tool.rotate"));
    CHECK(viewport->tool() == ViewTool::Rotate);
    CHECK(window.actions().find("tool.rotate")->checked());
    CHECK(window.actions().run("view.snap"));
    CHECK(viewport->snapping().enabled);
    const Toolbar& main = window.toolbars().front();
    CHECK(std::ranges::find(main.items, "tool.scale") != main.items.end());

    // A selection is drawn with the rotate tool's ring, frame after frame.
    const std::vector<u64> door{0x11};
    room.document.select(std::span<const u64>(door));
    for (int frame = 0; frame < 2; ++frame) {
        frames.frame(window, room.document);
    }
    CHECK(room.document.selection().size() == 1);
}

TEST_CASE("FilePrompts: unsaved changes are asked about before they are lost", "[editor][window][files]") {
    RoomDocument room;
    Frames frames;
    teserra::test::MemoryFileSystem disk;
    disk.addTextFile("/game/room.tscene", teserra::editor::test::kRoom);
    SceneFiles files(room.document, disk);
    REQUIRE(files.open("/game/room.tscene").has_value());
    FilePrompts prompts(files, "/game");
    EditorWindow window;
    addStandardActions(window, room.document);
    addFileActions(window, prompts);
    window.addOverlay([&prompts](EditorContext& context) { prompts.draw(context); });
    CHECK(window.menus().front().title == "File");
    CHECK_FALSE(window.actions().canRun("file.quit")); // no App draws this window

    // Nothing to lose: a new scene at once.
    CHECK(window.actions().run("file.new"));
    CHECK_FALSE(prompts.isAsking());
    CHECK(room.document.path().empty());

    // Changes: the question, drawn until it is answered; Cancel keeps everything.
    REQUIRE(files.open("/game/room.tscene").has_value());
    CHECK(window.actions().run("create.entity"));
    CHECK(window.actions().run("file.new"));
    CHECK(prompts.isAsking());
    frames.frame(window, room.document);
    CHECK(drawn("Unsaved changes"));
    prompts.answer(FilePrompts::Answer::Cancel);
    CHECK_FALSE(prompts.isAsking());
    CHECK(room.document.path() == "/game/room.tscene");

    // Save writes the file, then the new scene comes.
    CHECK(window.actions().run("file.new"));
    prompts.answer(FilePrompts::Answer::Save);
    CHECK_FALSE(room.document.modified());
    CHECK(room.document.path().empty());
    CHECK(textOf(disk, "/game/room.tscene").find("Entity") != std::string::npos);

    // Don't save drops the work; the scene opens as it was saved.
    prompts.openScene("/game/room.tscene");
    CHECK_FALSE(prompts.isAsking());
    CHECK(window.actions().run("create.entity"));
    const usize withNew = room.document.world().entityCount();
    prompts.openScene("/game/room.tscene");
    prompts.answer(FilePrompts::Answer::DontSave);
    CHECK(room.document.world().entityCount() == withNew - 1);
    CHECK_FALSE(room.document.modified());

    // A scene without a file asks for a name first: the dialog.
    files.newScene();
    CHECK(window.actions().run("create.entity"));
    CHECK(window.actions().run("file.save"));
    CHECK(prompts.isAsking());
    frames.frame(window, room.document);
    CHECK(drawn("Save scene as"));
}

TEST_CASE("FilePrompts: an autosave newer than its file is offered back on open", "[editor][window][files]") {
    RoomDocument room;
    Frames frames;
    teserra::test::MemoryFileSystem disk;
    disk.addTextFile("/game/room.tscene", teserra::editor::test::kRoom);
    disk.addTextFile("/game/room.tscene.autosave", teserra::editor::test::kRoom);
    SceneFiles files(room.document, disk);
    files.newScene();
    FilePrompts prompts(files, "/game");
    EditorWindow window;
    window.addOverlay([&prompts](EditorContext& context) { prompts.draw(context); });
    prompts.openScene("/game/room.tscene");
    CHECK(prompts.isAsking());
    frames.frame(window, room.document);
    CHECK(drawn("Recover unsaved work"));
}

TEST_CASE("ViewCamera: pixels and world points, panning and zooming around the mouse", "[editor][viewport]") {
    ViewCamera camera{.center = {10.0F, 5.0F}, .height = 10.0F};
    const Vec2 view{200.0F, 100.0F}; // 10 units high: 20 wide
    CHECK(camera.toWorld({100.0F, 50.0F}, view) == Vec2{10.0F, 5.0F});
    CHECK(camera.toWorld({0.0F, 0.0F}, view) == Vec2{0.0F, 10.0F}); // the top-left corner, y up
    CHECK(camera.toPixel({20.0F, 0.0F}, view) == Vec2{200.0F, 100.0F});

    camera.pan({10.0F, -10.0F}, view); // the mouse moved right and up: the world follows it, 0.1 a pixel
    CHECK(camera.center.x == Catch::Approx(9.0F));
    CHECK(camera.center.y == Catch::Approx(4.0F));

    const Vec2 mouse{150.0F, 25.0F};
    const Vec2 under = camera.toWorld(mouse, view);
    camera.zoom(2.0F, mouse, view);
    CHECK(camera.height < 10.0F);
    const Vec2 after = camera.toWorld(mouse, view);
    CHECK(after.x == Catch::Approx(under.x));
    CHECK(after.y == Catch::Approx(under.y));
    camera.zoom(-1000.0F, mouse, view);
    CHECK(camera.height == ViewCamera::kMaxHeight);

    const scene::ToolView tool = camera.toolView();
    CHECK(std::get<renderer::Orthographic>(tool.camera.projection).height == ViewCamera::kMaxHeight);
    CHECK(tool.world[3].x == Catch::Approx(camera.center.x));
}

TEST_CASE("gridStep: one, two or five of a power of ten, lines far enough apart", "[editor][viewport]") {
    CHECK(gridStep(10.0F, 1000.0F) == Catch::Approx(0.2F)); // 12 px is 0.12 units
    CHECK(gridStep(100.0F, 1000.0F) == Catch::Approx(2.0F));
    CHECK(gridStep(1000.0F, 1000.0F) == Catch::Approx(20.0F));
    CHECK(gridStep(4.0F, 1000.0F) == Catch::Approx(0.05F));
    CHECK(gridStep(0.0F, 1000.0F) == 1.0F);
}
