// The console and the viewport of the editor's window (#1022), used with the mouse and the keyboard: the log
// as it comes, filtered and cleared; the view of the edited scene zoomed, panned, clicked to select and
// dragged to move what is selected.

#include <teserra/core/log.hpp>
#include <teserra/core/profile_summary.hpp>
#include <teserra/core/profiler.hpp>
#include <teserra/editor/document.hpp>
#include <teserra/editor/editor_window.hpp>
#include <teserra/editor/panels/console.hpp>
#include <teserra/editor/panels/game.hpp>
#include <teserra/editor/panels/profiler.hpp>
#include <teserra/editor/panels/viewport.hpp>
#include <teserra/renderer/debug_draw.hpp>
#include <teserra/scene/physics.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/scene/ui_dock.hpp>

#include "editor_test_scene.hpp"
#include "window_frames.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

using namespace teserra;
using namespace teserra::editor;
using teserra::editor::test::RoomDocument;
using teserra::editor::test::WindowFrames;

namespace {

// The editor's window with the standard panels over the room.
struct RoomWindow {
    RoomWindow() {
        addStandardActions(window, room.document);
        addStandardPanels(window);
        frames.build(window, room.document);
        console = dynamic_cast<ConsolePanel*>(window.findPanel("Console"));
        viewport = dynamic_cast<ViewportPanel*>(window.findPanel("Viewport"));
        REQUIRE(console != nullptr);
        REQUIRE(viewport != nullptr);
    }

    // The lines of the console that show, as their text.
    std::vector<std::string> shownLines() {
        std::vector<std::string> shown;
        for (const ecs::Entity line : console->lines()) {
            if (frames.shows(line)) {
                shown.push_back(frames.textOf(line));
            }
        }
        return shown;
    }
    // The UI point of the world point `world` in the viewport.
    Vec2 uiOf(Vec2 world) {
        const Rect view = viewport->viewRect(); // in window positions, y down
        return WindowFrames::toWindow(view.position + viewport->camera().toPixel(world, view.size));
    }

    RoomDocument room;
    WindowFrames frames;
    EditorWindow window;
    ConsolePanel* console = nullptr;
    ViewportPanel* viewport = nullptr;
};

bool contains(const std::vector<std::string>& lines, std::string_view text) {
    return std::ranges::any_of(lines,
                               [&](const std::string& line) { return line.find(text) != std::string::npos; });
}

} // namespace

TEST_CASE("ConsolePanel: the log as it comes, filtered by the text typed, cleared by its button",
          "[editor][console][window]") {
    RoomWindow fixture;
    WindowFrames& frames = fixture.frames;
    TESERRA_LOG_INFO(LogCategory::App, "The crate is loaded");
    TESERRA_LOG_WARN(LogCategory::Assets, "The lamp has no texture");
    frames.settle();
    std::vector<std::string> lines = fixture.shownLines();
    CHECK(contains(lines, "The crate is loaded"));
    CHECK(contains(lines, "The lamp has no texture"));

    frames.click(fixture.console->filterField());
    frames.type("LAMP"); // whatever the case
    frames.settle();
    lines = fixture.shownLines();
    CHECK(contains(lines, "The lamp has no texture"));
    CHECK_FALSE(contains(lines, "The crate is loaded"));

    frames.click(fixture.console->clearButton());
    CHECK(fixture.shownLines().empty());
    // What comes after the clear shows, when it passes the filter.
    TESERRA_LOG_INFO(LogCategory::App, "Another lamp");
    frames.settle();
    CHECK(fixture.shownLines().size() == 1);
}

TEST_CASE("ViewportPanel: the wheel zooms around the mouse, a click selects what is under it",
          "[editor][viewport][window]") {
    RoomWindow fixture;
    WindowFrames& frames = fixture.frames;
    const Rect view = fixture.viewport->viewRect();
    REQUIRE(view.size.x > 100.0F);
    REQUIRE(view.size.y > 100.0F);
    CHECK(frames.shows(fixture.viewport->view()));

    // The wheel away zooms in, keeping the point under the mouse where it is.
    frames.mouse(fixture.uiOf({4.0F, 0.0F}));
    const f32 height = fixture.viewport->camera().height;
    frames.scroll(1.0F);
    CHECK(fixture.viewport->camera().height < height);
    const Vec2 crate = fixture.uiOf({4.0F, 0.0F});
    const Vec2 window = WindowFrames::toWindow(crate);
    CHECK(window.x == Catch::Approx(frames.input.mousePosition().x).margin(0.5F));

    // A click on the crate selects it; Ctrl and a click on the door's handle adds it; a click on nothing
    // selects nothing.
    frames.mouse(crate);
    frames.press();
    CHECK(teserra::editor::test::selected(fixture.room.document) == std::vector<u64>{0x14});
    frames.mouse(fixture.uiOf({2.5F, 1.0F}));
    frames.holding(platform::Key::LeftControl, [&] { frames.press(); });
    CHECK(fixture.room.document.selection().size() == 2);
    frames.mouse(fixture.uiOf({-3.0F, -3.0F}));
    frames.press();
    CHECK(fixture.room.document.selection().empty());
    CHECK_FALSE(fixture.room.document.canUndo()); // selecting is not an edit
}

TEST_CASE("ViewportPanel: a drag with the middle button pans, a box drag selects what it covers",
          "[editor][viewport][window]") {
    RoomWindow fixture;
    WindowFrames& frames = fixture.frames;
    const Vec2 center = fixture.viewport->camera().center;
    const Rect view = frames.rectOf(fixture.viewport->view());
    const Vec2 middle = view.position + (view.size * 0.5F);
    frames.mouse(middle);
    frames.input.processEvent(
        platform::MouseButtonChanged{.button = platform::MouseButton::Middle, .down = true});
    frames.frame();
    frames.mouse(middle + Vec2{100.0F, 0.0F});
    frames.input.processEvent(
        platform::MouseButtonChanged{.button = platform::MouseButton::Middle, .down = false});
    frames.frame();
    CHECK(fixture.viewport->camera().center.x < center.x); // the world follows the mouse to the right

    // A box from below-left of the crate to above-right of it takes the crate and nothing at the origin.
    fixture.viewport->setTool(ViewTool::Select);
    frames.mouse(fixture.uiOf({3.0F, -1.0F}));
    frames.input.processEvent(
        platform::MouseButtonChanged{.button = platform::MouseButton::Left, .down = true});
    frames.frame();
    frames.mouse(fixture.uiOf({3.5F, -0.5F}));
    frames.mouse(fixture.uiOf({5.0F, 1.0F}));
    frames.input.processEvent(
        platform::MouseButtonChanged{.button = platform::MouseButton::Left, .down = false});
    frames.frame();
    CHECK(teserra::editor::test::selected(fixture.room.document) == std::vector<u64>{0x14});
}

TEST_CASE("ViewportPanel: the move tool drags the selection, snapped, as one step to undo",
          "[editor][viewport][window]") {
    RoomWindow fixture;
    WindowFrames& frames = fixture.frames;
    const std::vector<u64> crate{0x14};
    fixture.room.document.select(std::span<const u64>(crate));
    fixture.viewport->snapping().enabled = true;
    fixture.viewport->snapping().pixels = false;
    fixture.viewport->snapping().step = 1.0F;
    frames.settle();
    REQUIRE(fixture.viewport->tool() == ViewTool::Move);

    // From the middle of the crate's handle, one and a bit units to the right and up.
    frames.mouse(fixture.uiOf({4.0F, 0.0F}));
    frames.input.processEvent(
        platform::MouseButtonChanged{.button = platform::MouseButton::Left, .down = true});
    frames.frame();
    frames.mouse(fixture.uiOf({4.6F, 0.6F}));
    frames.mouse(fixture.uiOf({5.2F, 1.1F}));
    frames.input.processEvent(
        platform::MouseButtonChanged{.button = platform::MouseButton::Left, .down = false});
    frames.frame();
    const ecs::Entity box = fixture.room.at(0x14);
    const Vec3 moved = fixture.room.document.world().get<scene::Transform>(box).position;
    CHECK(moved.x == Catch::Approx(5.0F));
    CHECK(moved.y == Catch::Approx(1.0F));
    CHECK(fixture.room.document.history().size() == 1);
    REQUIRE(teserra::editor::test::undo(fixture.room.document));
    CHECK(fixture.room.document.world().get<scene::Transform>(box).position.x == Catch::Approx(4.0F));
}

TEST_CASE("ViewportPanel: where the mouse is shows in a strip under the view, not over the picture",
          "[editor][viewport][window]") {
    RoomWindow fixture;
    WindowFrames& frames = fixture.frames;
    frames.mouse(fixture.uiOf({1.0F, 1.0F}));
    frames.settle();
    const ecs::Entity pointer = fixture.viewport->pointerText();
    CHECK(frames.textOf(pointer) == "1.00, 1.00");
    const Rect text = frames.rectOf(pointer);
    const Rect view = frames.rectOf(fixture.viewport->view());
    CHECK(text.position.y + text.size.y <= view.position.y + 0.5F); // y up: below the view
}

TEST_CASE("ViewportPanel: the grid is drawn under the scene's sprites and the tool over them",
          "[editor][viewport][window]") {
    if (!renderer::kDebugDrawCompiled) {
        SKIP("debug draw is compiled out");
    }
    RoomWindow fixture;
    WindowFrames& frames = fixture.frames;
    ecs::World& edited = fixture.room.document.world();
    renderer::DebugDrawList& under = edited.resource<renderer::DebugUnderlay>().lines;
    renderer::DebugDrawList& over = edited.resource<renderer::DebugDrawList>();
    const auto oneFrame = [&] {
        under.clear(); // as the App's extraction takes them each frame
        over.clear();
        frames.frame();
    };
    oneFrame();
    CHECK_FALSE(under.vertices().empty()); // the grid and its axes
    CHECK(over.vertices().empty());        // nothing selected: no tool

    const std::array door{u64{0x11}};
    fixture.room.document.select(std::span<const u64>(door));
    oneFrame();
    CHECK_FALSE(over.vertices().empty()); // the move tool of the door
    fixture.viewport->showGrid() = false;
    oneFrame();
    CHECK(under.vertices().empty());
    CHECK_FALSE(over.vertices().empty());
}

TEST_CASE("GamePanel: a tab beside the viewport; one of the two views draws the scene, the shown one or the "
          "one the mouse is over",
          "[editor][game][window]") {
    RoomWindow fixture;
    WindowFrames& frames = fixture.frames;
    EditorWindow& window = fixture.window;
    auto* game = dynamic_cast<GamePanel*>(window.findPanel("Game"));
    REQUIRE(game != nullptr);
    ViewportPanel& viewport = *fixture.viewport;
    renderer::DebugDrawList& grid = fixture.room.document.world().resource<renderer::DebugUnderlay>().lines;
    // A layout docked, and the frames until the views it shows have been laid out and updated.
    const auto dock = [&](const scene::DockLayout& layout) {
        REQUIRE(window.loadLayout(layout.write()));
        for (int frame = 0; frame < 12; ++frame) {
            frames.frame();
        }
    };

    // By default a tab of the viewport's area, behind it: the viewport draws the scene.
    CHECK(window.layout().areaOf("Game") == window.layout().areaOf("Viewport"));
    frames.settle();
    CHECK_FALSE(game->drawsScene());
    CHECK_FALSE(frames.shows(game->elsewhereText()));
    CHECK_FALSE(frames.shows(viewport.elsewhereText()));

    // Its tab shown: it draws the scene through the scene's cameras, and the viewport draws no grid or tool.
    scene::DockLayout layout = window.layout();
    REQUIRE(layout.activate("Game"));
    dock(layout);
    CHECK_FALSE(frames.shows(viewport.view()));
    CHECK(game->drawsScene());
    CHECK_FALSE(frames.shows(game->elsewhereText()));
    CHECK(frames.shows(game->noCameraText())); // the room has no Camera
    grid.clear();
    frames.frame();
    CHECK(grid.vertices().empty());

    // Side by side: one of the two draws it and the other says so; the mouse over a view gives it to that
    // one.
    const std::optional<scene::DockLayout::NodeId> middle = layout.areaOf("Viewport");
    REQUIRE(middle.has_value());
    REQUIRE(layout.dockBeside("Game", middle.value_or(layout.root()), scene::DockSide::Right));
    dock(layout);
    REQUIRE(frames.shows(viewport.view()));
    REQUIRE(frames.shows(game->view()));
    CHECK(game->drawsScene() == frames.shows(viewport.elsewhereText()));
    CHECK(game->drawsScene() != frames.shows(game->elsewhereText()));
    frames.hover(viewport.view());
    frames.settle();
    CHECK_FALSE(game->drawsScene());
    CHECK(frames.shows(game->elsewhereText()));
    CHECK_FALSE(frames.shows(viewport.elsewhereText()));
    CHECK_FALSE(frames.shows(game->noCameraText()));
    frames.hover(game->view());
    frames.settle();
    CHECK(game->drawsScene());
    CHECK(frames.shows(viewport.elsewhereText()));
}

TEST_CASE("ViewportPanel: the corner of the view shows what the scene's last frame drew, while Stats is on",
          "[editor][viewport][window]") {
    RoomWindow fixture;
    WindowFrames& frames = fixture.frames;
    ViewportPanel& viewport = *fixture.viewport;
    const ecs::Entity stats = viewport.statsText();
    frames.settle();
    CHECK(frames.shows(stats));
    // No App here, so no frame rate or draw calls; the entities are the world's, the memory the program's.
    const ecs::World& scene = fixture.room.document.world();
    const std::string text = frames.textOf(stats);
    CHECK(text.starts_with(std::format("Entities {}\nSprites 0\nLights 0\nMemory ", scene.entityCount())));
    CHECK(text.ends_with(" MB"));

    // The packet the App extracted last from the scene.
    renderer::FramePacket& packet = fixture.room.document.world().resource<scene::RenderExtraction>().packet;
    packet.sprites.resize(3);
    packet.lights.resize(1);
    frames.frame();
    CHECK(frames.textOf(stats).find("Sprites 3\nLights 1\n") != std::string::npos);

    viewport.showStats() = false;
    frames.settle();
    CHECK_FALSE(frames.shows(stats));
}

TEST_CASE("EditorWindow: a tab's x closes its panel, and the Window menu brings it back where it was",
          "[editor][game][window]") {
    RoomWindow fixture;
    WindowFrames& frames = fixture.frames;
    EditorWindow& window = fixture.window;
    ecs::World& world = frames.scene.world();
    ecs::Entity close;
    world.view<const scene::UiDockClose>().each([&](ecs::Entity entity, const scene::UiDockClose& tab) {
        if (tab.panel == "Game") {
            close = entity;
        }
    });
    REQUIRE_FALSE(close.isNull());
    frames.click(close);
    frames.settle();
    CHECK_FALSE(window.layout().contains("Game"));
    CHECK(window.takeLayoutChanged()); // saved as the user's layout

    REQUIRE(window.actions().run("window.show.Game"));
    frames.settle();
    REQUIRE(window.layout().contains("Game"));
    CHECK(window.layout().areaOf("Game") == window.layout().areaOf("Viewport")); // its place in the design
    CHECK(frames.shows(window.panelRoot("Game")));
}

TEST_CASE(
    "ViewportPanel: Colliders and Cameras in the bar draw their outlines, and change nothing of the scene",
    "[editor][viewport][window]") {
    if (!renderer::kDebugDrawCompiled) {
        SKIP("debug draw is compiled out");
    }
    RoomWindow fixture;
    WindowFrames& frames = fixture.frames;
    ViewportPanel& viewport = *fixture.viewport;
    Document& document = fixture.room.document;
    // A camera that sees 4 units high, and a body's circle on the crate, beside the room's two boxes.
    const std::array crate{fixture.room.at(0x14)};
    REQUIRE(document
                .change("Shapes", crate,
                        [&](ecs::World& world) -> Result<void> {
                            world.add<scene::Collider2D>(
                                crate[0], scene::Collider2D{.shape = scene::ColliderShape::Circle});
                            world.add<renderer::Camera>(
                                fixture.room.at(0x13),
                                renderer::Camera{.projection = renderer::Orthographic{.height = 4.0F}});
                            return {};
                        })
                .has_value());
    const std::string before = fixture.room.file();
    renderer::DebugDrawList& lines = document.world().resource<renderer::DebugDrawList>();
    const auto linesDrawn = [&] {
        document.select(std::span<const u64>{}); // no selection or handles
        lines.clear();
        frames.frame();
        return lines.lineCount();
    };
    CHECK_FALSE(viewport.showColliders());
    REQUIRE(viewport.showCameras());
    const usize cameras = linesDrawn();
    CHECK(cameras == 4); // the camera's view, at the game's aspect
    CHECK(viewport.gameAspect() == Catch::Approx(16.0F / 9.0F));

    viewport.showColliders() = true;
    const usize both = linesDrawn();
    CHECK(both > cameras + 8); // the two boxes and the circle
    viewport.showCameras() = false;
    CHECK(linesDrawn() == both - cameras);
    viewport.showColliders() = false;
    CHECK(linesDrawn() == 0);
    CHECK(fixture.room.file() == before);
}

TEST_CASE("ProfilerPanel: the parts of the last frame as bars, largest first, adding up to its time",
          "[editor][profiler][window]") {
    Profiler& profiler = Profiler::instance();
    profiler.setRecording(true);
    profiler.setPaused(false);
    profiler.configure({.historyFrames = 8});
    RoomWindow fixture;
    WindowFrames& frames = fixture.frames;
    auto* panel = dynamic_cast<ProfilerPanel*>(fixture.window.findPanel("Profiler"));
    REQUIRE(panel != nullptr);
    CHECK(fixture.window.layout().areaOf("Profiler") == fixture.window.layout().areaOf("Console"));
    scene::DockLayout layout = fixture.window.layout();
    REQUIRE(layout.activate("Profiler"));
    REQUIRE(fixture.window.loadLayout(layout.write()));
    frames.settle();

    // A frame with a system of the game and the physics, measured as the engine's zones are.
    profiler.endFrame();
    const auto zone = [&](std::string_view name, int waitMs) {
        Profiler::ThreadState* state = profiler.beginZone();
        REQUIRE(state != nullptr);
        const u64 start = Profiler::now();
        std::this_thread::sleep_for(std::chrono::milliseconds(waitMs));
        profiler.endZone(*state, profiler.intern(name), start);
    };
    zone("game.walk", 4);
    zone("teserra.physics", 2);
    profiler.endFrame();
    for (u32 frame = 0; frame <= ProfilerPanel::kRefreshFrames; ++frame) {
        frames.frame();
    }
    const std::vector<ProfileShare>& shares = panel->cpuShares();
    REQUIRE_FALSE(shares.empty());
    u64 total = 0;
    for (const ProfileShare& share : shares) {
        total += share.ns;
    }
    // The newest frame now holds the window's own frames too; whatever it is, its parts add up to it.
    REQUIRE(profiler.frame(0) != nullptr);
    CHECK(total == profiler.frame(0)->durationNs());
    CHECK(frames.textOf(panel->cpuHeading()).starts_with("CPU, main thread: "));
    usize shown = 0;
    for (const ProfilerPanel::Bar& bar : panel->cpuBars()) {
        if (frames.shows(bar.row)) {
            ++shown;
            CHECK_FALSE(frames.textOf(bar.name).empty());
            CHECK(frames.textOf(bar.time).ends_with("%"));
        }
    }
    CHECK(shown == std::min(shares.size(), ProfilerPanel::kCpuBars));
    profiler.configure({});
}

TEST_CASE("ViewportPanel: Lit in the bar shows the scene with its lights or in its own colors",
          "[editor][viewport][window]") {
    RoomWindow fixture;
    WindowFrames& frames = fixture.frames;
    ViewportPanel& viewport = *fixture.viewport;
    CHECK(viewport.litView().lit);
    viewport.lit() = false;
    frames.frame();
    CHECK_FALSE(viewport.litView().lit);
    CHECK(viewport.litView().world == viewport.camera().toolView().world); // the same camera
}
