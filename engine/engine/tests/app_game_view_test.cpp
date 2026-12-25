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
    CHECK(app.gameViewTarget().isNull()); // made with the first frame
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
