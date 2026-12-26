// The game in a part of the window (#1020), on the Null backend: the active scene is drawn into a texture of
// the game view's size and looks as in a window of that size, its UI and mouse are measured from where a tool
// shows it, the game gets the input only while the tool says so, and a tool's camera replaces the scene's.

#include <teserra/engine/app.hpp>
#include <teserra/platform/key.hpp>
#include <teserra/rhi_null/null_device.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/scene/ui.hpp>

#include "headless_platform.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <format>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace teserra;
using namespace teserra::engine;

namespace {

AppConfig nullConfig(UVec2 windowSize, u64 frames) {
    return {.title = "Game view test",
            .windowSize = windowSize,
            .backend = rhi::Backend::Null,
            .maxFrames = frames};
}

// A camera showing 10 units vertically, and three sprites in a row from x = 0 on, one unit apart.
void buildScene(App& app, scene::Scene& level) {
    const assets::Asset<renderer::Texture> white = app.assets().load<renderer::Texture>("game://white", [&] {
        constexpr std::array kWhite{std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}};
        return renderer::Texture::create(app.device(), {1, 1}, kWhite, rhi::Format::Rgba8Srgb, "White");
    });
    const ecs::Entity camera = level.spawn();
    level.add<scene::Transform>(camera);
    level.add<scene::Camera>(camera, scene::Camera{.projection = scene::Orthographic{.height = 10.0F}});
    for (int i = 0; i < 3; ++i) {
        const ecs::Entity sprite = level.spawn();
        level.add<scene::Transform>(sprite, scene::Transform{.position = {static_cast<f32>(i), 0.0F, 0.0F}});
        level.add<scene::SpriteRenderer>(sprite, scene::SpriteRenderer{.texture = white});
    }
}

} // namespace

TEST_CASE("App: a scene in a game view looks as in a window of that size", "[engine][app][game_view]") {
    App window(nullConfig({320, 180}, 1), std::make_unique<test::HeadlessPlatform>());
    REQUIRE(window.isInitialized());
    scene::Scene& alone = window.scenes().create("level");
    buildScene(window, alone);
    REQUIRE(window.run(alone) == 0);
    const scene::RenderExtraction& expected = alone.world().resource<scene::RenderExtraction>();

    App app(nullConfig({1280, 720}, 1), std::make_unique<test::HeadlessPlatform>());
    REQUIRE(app.isInitialized());
    app.setGameView(
        {.size = {320, 180}, .shownAt = {.position = {400.0F, 200.0F}, .size = {320.0F, 180.0F}}});
    CHECK_FALSE(app.gameViewTarget().isNull()); // made at once, for a tool to show this frame
    scene::Scene& level = app.scenes().create("level");
    buildScene(app, level);
    REQUIRE(app.run(level) == 0);

    const scene::RenderExtraction& extraction = level.world().resource<scene::RenderExtraction>();
    CHECK(extraction.targetSize == UVec2{320, 180});
    REQUIRE(extraction.packet.views.size() == 1);
    REQUIRE(expected.packet.views.size() == 1);
    CHECK(extraction.packet.views[0].camera.viewProjection == expected.packet.views[0].camera.viewProjection);
    CHECK(extraction.packet.views[0].camera.viewportSize == Vec2{320.0F, 180.0F});
    CHECK(extraction.packet.sprites.size() == expected.packet.sprites.size());
    CHECK(level.world().resource<scene::UiScreen>().outputSize == UVec2{320, 180});

    const renderer::FrameTarget* target = app.renderer().renderTarget(app.gameViewTarget());
    REQUIRE(target != nullptr);
    CHECK(target->size == UVec2{320, 180});
    const auto& device = static_cast<rhi::null::NullDevice&>(app.device());
    REQUIRE(device.submitted().size() == 1);
    const std::string commands = rhi::describeCommands(*device.submitted()[0]);
    // The scene composited into the game view, then the window cleared for the tool.
    const usize intoView = commands.find(std::format("color0={}", target->texture));
    REQUIRE(intoView != std::string::npos);
    CHECK(commands.find("SetViewport x=0 y=0 width=320 height=180") != std::string::npos);
    CHECK(commands.find("width=1280") == std::string::npos);
}

TEST_CASE("App: a new game view size makes a new target, and none draws into the window again",
          "[engine][app][game_view]") {
    App app(nullConfig({640, 360}, 0), std::make_unique<test::HeadlessPlatform>());
    REQUIRE(app.isInitialized());
    scene::Scene& level = app.scenes().create("level");
    buildScene(app, level);
    app.setGameView({.size = {200, 100}});
    std::vector<UVec2> sizes;
    renderer::RenderTargetHandle first{};
    level.systems().add(ecs::Phase::Last, "resize_view", [&](ecs::SystemContext&) {
        sizes.push_back(level.world().resource<scene::RenderExtraction>().targetSize);
        if (app.frameCount() == 0) {
            first = app.gameViewTarget();
            app.setGameView({.size = {300, 150}});
            CHECK(app.renderer().renderTarget(first) == nullptr);
            // The new size has its target in the same frame.
            const renderer::FrameTarget* resized = app.renderer().renderTarget(app.gameViewTarget());
            REQUIRE(resized != nullptr);
            CHECK(resized->size == UVec2{300, 150});
        } else if (app.frameCount() == 1) {
            CHECK(app.gameViewTarget() != first);
            app.setGameView({});
            CHECK(app.gameViewTarget().isNull());
        } else {
            app.quit();
        }
    });
    REQUIRE(app.run(level) == 0);
    CHECK(sizes == std::vector<UVec2>{{200, 100}, {300, 150}, {640, 360}});
}

TEST_CASE("App: the game's UI and mouse are measured from where the game view is shown",
          "[engine][app][game_view]") {
    auto platform = std::make_unique<test::HeadlessPlatform>();
    platform->queueEvent(1, platform::MouseMoved{.position = {150.0F, 70.0F}});
    App app(nullConfig({640, 360}, 1), std::move(platform));
    REQUIRE(app.isInitialized());
    // A 320 x 180 texture shown at twice its size, 100 across and 50 down.
    app.setGameView({.size = {320, 180}, .shownAt = {.position = {100.0F, 50.0F}, .size = {640.0F, 360.0F}}});
    scene::Scene& level = app.scenes().create("level");
    buildScene(app, level);
    REQUIRE(app.run(level) == 0);

    const scene::UiScreen& screen = level.world().resource<scene::UiScreen>();
    CHECK(screen.outputSize == UVec2{320, 180});
    CHECK(screen.windowSize == UVec2{640, 360});
    CHECK(screen.mousePosition == Vec2{50.0F, 20.0F});
    CHECK(level.world().resource<platform::Input>().mousePosition() == Vec2{50.0F, 20.0F});
    CHECK(app.input().mousePosition() == Vec2{50.0F, 20.0F});
    CHECK(app.windowInput().mousePosition() == Vec2{150.0F, 70.0F});
}

TEST_CASE("App: the game gets the input only while the game view says so", "[engine][app][game_view]") {
    auto platform = std::make_unique<test::HeadlessPlatform>();
    platform->queueEvent(1, platform::KeyChanged{.key = platform::Key::W, .down = true, .repeat = false});
    platform->queueEvent(3, platform::KeyChanged{.key = platform::Key::E, .down = true, .repeat = false});
    App app({.title = "Game view input test", .backend = std::nullopt, .maxFrames = 4}, std::move(platform));
    scene::Scene& level = app.scenes().create("level");
    std::vector<std::string> seen;
    level.systems()
        .add(ecs::Phase::Update, "read_input",
             [&](ecs::SystemContext& context) {
                 const auto& input = context.resource<const platform::Input>();
                 seen.push_back(std::format("{}{}{}", input.isDown(platform::Key::W) ? "W" : "-",
                                            input.isDown(platform::Key::E) ? "E" : "-",
                                            app.windowInput().isDown(platform::Key::E) ? "e" : "-"));
                 if (app.frameCount() == 1) {
                     app.setGameView({.input = false}); // a tool takes the keyboard: W is let go
                 }
             })
        .readsResource<platform::Input>();
    REQUIRE(app.run(level) == 0);
    CHECK(seen == std::vector<std::string>{"W--", "W--", "--e", "--e"});
}

TEST_CASE("App: a tool's camera replaces the scene's cameras and leaves them unchanged",
          "[engine][app][game_view]") {
    App app(nullConfig({640, 360}, 2), std::make_unique<test::HeadlessPlatform>());
    REQUIRE(app.isInitialized());
    scene::Scene& level = app.scenes().create("level");
    buildScene(app, level);
    const scene::Camera camera = scene::Camera{.projection = scene::Orthographic{.height = 2.0F}};
    app.setGameView(
        {.size = {200, 100},
         .camera = scene::ToolView{.camera = camera,
                                   .world = scene::Transform{.position = {50.0F, 0.0F, 0.0F}}.matrix()}});
    REQUIRE(app.run(level) == 0);

    const scene::RenderExtraction& extraction = level.world().resource<scene::RenderExtraction>();
    REQUIRE(extraction.packet.views.size() == 1);
    CHECK(extraction.viewCameras == std::vector<ecs::Entity>{ecs::Entity{}});
    CHECK(extraction.packet.views[0].camera.position.x == 50.0F);
    CHECK(extraction.packet.sprites.empty()); // the sprites are at x 0 to 2, far from the tool's view
    usize cameras = 0;
    for (const auto& [entity, sceneCamera, transform] :
         level.world().view<const scene::Camera, const scene::Transform>()) {
        CHECK(std::get<scene::Orthographic>(sceneCamera.projection).height == 10.0F);
        CHECK(transform.position == Vec3{0.0F});
        ++cameras;
    }
    CHECK(cameras == 1);

    app.setGameView({});
    CHECK_FALSE(app.gameView().camera.has_value());
}

namespace {

// How often each phase of `scene` ran, counted by systems added to it.
struct PhaseCounts {
    int startup = 0;
    int fixed = 0;
    int update = 0;
    int post = 0;
};

void countPhases(scene::Scene& scene, PhaseCounts& counts) {
    scene.systems().add(ecs::Phase::Startup, "count_startup",
                        [&counts](ecs::SystemContext&) { ++counts.startup; });
    scene.systems().add(ecs::Phase::FixedUpdate, "count_fixed",
                        [&counts](ecs::SystemContext&) { ++counts.fixed; });
    scene.systems().add(ecs::Phase::Update, "count_update",
                        [&counts](ecs::SystemContext&) { ++counts.update; });
    scene.systems().add(ecs::Phase::PostUpdate, "count_post",
                        [&counts](ecs::SystemContext&) { ++counts.post; });
}

} // namespace

TEST_CASE("App: a tool's window is the active scene while the scene it edits is drawn into the game view",
          "[engine][app][game_view]") {
    auto platform = std::make_unique<test::HeadlessPlatform>();
    platform->queueEvent(1, platform::MouseMoved{.position = {500.0F, 300.0F}});
    App app(nullConfig({1280, 720}, 3), std::move(platform));
    REQUIRE(app.isInitialized());
    scene::Scene& edited = app.scenes().create("edited");
    buildScene(app, edited);
    PhaseCounts editedRan;
    countPhases(edited, editedRan);
    scene::Scene& tool = app.scenes().create("tool");
    PhaseCounts toolRan;
    countPhases(tool, toolRan);
    // The viewport of the tool: a UI rect that shows the game view's texture, 400 across and 200 down.
    const ecs::Entity viewport = tool.spawn();
    tool.add<scene::UiRect>(viewport,
                            scene::UiRect::anchored({0.0F, 1.0F}, {400.0F, -200.0F}, {320.0F, 180.0F}));
    tool.add<scene::SpriteRenderer>(viewport);
    app.setGameView({.size = {320, 180},
                     .shownAt = {.position = {400.0F, 200.0F}, .size = {320.0F, 180.0F}},
                     .input = false,
                     .scene = &edited,
                     .running = false});
    REQUIRE(app.run(tool) == 0);

    // The edited scene is drawn at the texture's size, with its own camera and sprites, and does not run.
    const scene::RenderExtraction& drawn = edited.world().resource<scene::RenderExtraction>();
    CHECK(drawn.targetSize == UVec2{320, 180});
    CHECK(drawn.packet.views.size() == 1);
    CHECK(drawn.packet.sprites.size() == 3);
    CHECK(edited.world().resource<scene::UiScreen>().outputSize == UVec2{320, 180});
    CHECK(editedRan.startup == 0);
    CHECK(editedRan.fixed == 0);
    CHECK(editedRan.update == 0);
    CHECK(editedRan.post == 3);
    CHECK(edited.time().elapsedSeconds() == 0.0);
    // The tool's window takes the whole window and its mouse, and runs as a game does.
    const scene::UiScreen& screen = tool.world().resource<scene::UiScreen>();
    CHECK(screen.outputSize == UVec2{1280, 720});
    CHECK(screen.windowSize == UVec2{1280, 720});
    CHECK(screen.mousePosition == Vec2{500.0F, 300.0F});
    CHECK(tool.world().resource<scene::RenderExtraction>().targetSize == UVec2{1280, 720});
    CHECK(toolRan.startup == 1);
    CHECK(toolRan.update == 3);
    // The renderer's scene target is the game view's: the tool's window is only UI over the window.
    CHECK(app.renderer().stats().sceneSize == UVec2{320, 180});
    CHECK(app.renderer().stats().views == 1);
    REQUIRE_FALSE(app.gameViewTarget().isNull());
}

TEST_CASE("App: a scene a tool plays starts, runs its fixed steps on its own time and gets the game's input",
          "[engine][app][game_view]") {
    auto platform = std::make_unique<test::HeadlessPlatform>();
    platform->queueEvent(1, platform::KeyChanged{.key = platform::Key::W, .down = true, .repeat = false});
    platform->queueEvent(1, platform::MouseMoved{.position = {450.0F, 230.0F}});
    AppConfig config = nullConfig({1280, 720}, 4);
    config.frameTime = std::chrono::milliseconds{50};
    config.fixedStep = std::chrono::milliseconds{25};
    App app(config, std::move(platform));
    REQUIRE(app.isInitialized());
    scene::Scene& played = app.scenes().create("played");
    buildScene(app, played);
    PhaseCounts playedRan;
    countPhases(played, playedRan);
    played.time().setTimeScale(0.5F); // the game runs at half speed: one step of 25 ms a frame of 50 ms
    scene::Scene& tool = app.scenes().create("tool");
    PhaseCounts toolRan;
    countPhases(tool, toolRan);
    app.setGameView({.size = {320, 180},
                     .shownAt = {.position = {400.0F, 200.0F}, .size = {320.0F, 180.0F}},
                     .scene = &played});
    REQUIRE(app.run(tool) == 0);

    CHECK(playedRan.startup == 1);
    CHECK(playedRan.update == 4);
    // The game runs at half speed, so it steps half as often as the tool's window, on the frame's time.
    CHECK(playedRan.fixed > 0);
    CHECK(toolRan.fixed == 2 * playedRan.fixed);
    CHECK(played.world().resource<platform::Input>().isDown(platform::Key::W));
    CHECK(played.world().resource<scene::UiScreen>().mousePosition == Vec2{50.0F, 30.0F});
    CHECK(tool.world().resource<platform::Input>().mousePosition() == Vec2{450.0F, 230.0F});
    CHECK(tool.world().resource<platform::Input>().isDown(platform::Key::W));
}

TEST_CASE("App: a tool runs a paused scene one fixed step at a time", "[engine][app][game_view]") {
    AppConfig config = nullConfig({1280, 720}, 6);
    config.frameTime = std::chrono::milliseconds{4}; // a fast window: several frames to a fixed step
    App app(config, std::make_unique<test::HeadlessPlatform>());
    REQUIRE(app.isInitialized());
    scene::Scene& played = app.scenes().create("played");
    buildScene(app, played);
    PhaseCounts ran;
    countPhases(played, ran);
    scene::Scene& tool = app.scenes().create("tool");
    app.setGameView({.size = {320, 180}, .scene = &played, .running = false});
    int frame = 0;
    // Paused, but for the frames after the second and the fourth.
    const AppCallbacks callbacks{.update = [&](App& running, f32) {
        ++frame;
        const bool step = frame == 2 || frame == 4;
        running.setGameView({.size = {320, 180}, .scene = &played, .running = step, .singleStep = step});
    }};
    REQUIRE(app.run(tool, callbacks) == 0);

    CHECK(frame == 6);
    CHECK(ran.update == 2);
    CHECK(ran.fixed == 2); // each step moves the physics once, though 4 ms are no fixed step
    CHECK(played.time().elapsedSeconds() == Catch::Approx(2.0 / 60.0));
}
