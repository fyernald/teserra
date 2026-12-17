// App with a rendered scene, on the Null backend: the active scene's Input resource follows the events,
// extraction gets the scene target's size, without a render callback the App draws the extracted sprites, and
// cameras can render at a fixed resolution or into their own targets.

#include <teserra/engine/app.hpp>
#include <teserra/platform/key.hpp>
#include <teserra/rhi_null/null_device.hpp>
#include <teserra/scene/lights.hpp>
#include <teserra/scene/post_process.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/tilemap.hpp>
#include <teserra/scene/tileset.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/test/allocation_counter.hpp>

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

AppConfig nullConfig(u64 frames) {
    return {.title = "Null scene test",
            .windowSize = {640, 360},
            .backend = rhi::Backend::Null,
            .maxFrames = frames};
}

usize countOf(const std::string& text, const std::string& word) {
    usize count = 0;
    for (usize at = text.find(word); at != std::string::npos; at = text.find(word, at + word.size())) {
        ++count;
    }
    return count;
}

// A white 1x1 texture on the App's device.
assets::Asset<renderer::Texture> whiteTexture(App& app) {
    return app.assets().load<renderer::Texture>("game://white", [&] {
        constexpr std::array kWhite{std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}};
        return renderer::Texture::create(app.device(), {1, 1}, kWhite, rhi::Format::Rgba8Srgb, "White");
    });
}

// A camera showing 10 units vertically and `sprites` sprites in a row from x = 0 on, one unit apart.
void buildScene(scene::Scene& level, const assets::Asset<renderer::Texture>& texture, int sprites) {
    const ecs::Entity camera = level.spawn();
    level.add<scene::Transform>(camera);
    level.add<scene::Camera>(camera, scene::Camera{.projection = scene::Orthographic{.height = 10.0F}});
    for (int i = 0; i < sprites; ++i) {
        const ecs::Entity sprite = level.spawn();
        level.add<scene::Transform>(sprite, scene::Transform{.position = {static_cast<f32>(i), 0.0F, 0.0F}});
        level.add<scene::SpriteRenderer>(sprite, scene::SpriteRenderer{.texture = texture});
    }
}

} // namespace

TEST_CASE("App: the active scene's sprites are drawn without a render callback",
          "[engine][app][scene][render]") {
    App app(nullConfig(2), std::make_unique<test::HeadlessPlatform>());
    REQUIRE(app.isInitialized());
    scene::Scene& level = app.scenes().create("level");
    buildScene(level, whiteTexture(app), 2);
    // Far outside the view: culled.
    const ecs::Entity far = level.spawn();
    level.add<scene::Transform>(far, scene::Transform{.position = {500.0F, 0.0F, 0.0F}});
    level.add<scene::SpriteRenderer>(far, scene::SpriteRenderer{.texture = whiteTexture(app)});

    CHECK(app.run(level) == 0);

    const auto& extraction = level.world().resource<scene::RenderExtraction>();
    CHECK(extraction.targetSize == UVec2{640, 360});
    CHECK(extraction.packet.views.size() == 1);
    CHECK(extraction.packet.sprites.size() == 2);
    CHECK(extraction.culledSprites == 1);

    const auto& device = static_cast<rhi::null::NullDevice&>(app.device());
    REQUIRE(device.submitted().size() == 1);
    const std::string commands = rhi::describeCommands(*device.submitted()[0]);
    CHECK(countOf(commands, "DrawIndexed") == 1); // both sprites in one batch
    CHECK(commands.find("BeginRenderPass") != std::string::npos);
}

TEST_CASE("App: the active scene's tilemaps are drawn from cached chunk meshes",
          "[engine][app][scene][render]") {
    App app(nullConfig(3), std::make_unique<test::HeadlessPlatform>());
    REQUIRE(app.isInitialized());
    scene::Scene& level = app.scenes().create("level");
    buildScene(level, whiteTexture(app), 1);
    const rhi::TextureHandle tiles = *app.device().createTexture({.width = 16, .height = 16});
    const assets::Asset<renderer::Texture> texture =
        app.assets().load<renderer::Texture>("game://tiles", [&]() -> Result<renderer::Texture> {
            return renderer::Texture(app.device(), tiles, {16, 16});
        });
    const assets::Asset<scene::Tileset> tileset = app.assets().load<scene::Tileset>(
        "game://tileset", [&] { return scene::Tileset::grid(texture, {.cellSize = {16, 16}}); });

    const ecs::Entity map = level.spawn();
    level.add<scene::Transform>(map);
    scene::Tilemap tilemap;
    tilemap.addLayer("ground").setTile({-1, 0}, 1);
    tilemap.layers[0].setTile({0, 0}, 1);
    level.add<scene::Tilemap>(map, std::move(tilemap));
    level.add<scene::TilemapRenderer>(map, scene::TilemapRenderer{.tileset = tileset});

    CHECK(app.run(level) == 0);
    const auto& extraction = level.world().resource<scene::RenderExtraction>();
    CHECK(extraction.packet.tilemapChunks.size() == 2);
    CHECK(extraction.builtChunks == 0); // built in the first frame, reused since

    const auto& device = static_cast<rhi::null::NullDevice&>(app.device());
    REQUIRE(device.submitted().size() == 1);
    const std::string commands = rhi::describeCommands(*device.submitted()[0]);
    CHECK(countOf(commands, "DrawIndexed") == 3); // two chunks under one sprite batch
}

TEST_CASE("App: a scene without a camera is cleared", "[engine][app][scene][render]") {
    App app(nullConfig(1), std::make_unique<test::HeadlessPlatform>());
    scene::Scene& level = app.scenes().create("level");
    CHECK(app.run(level) == 0);
    const auto& device = static_cast<rhi::null::NullDevice&>(app.device());
    REQUIRE(device.submitted().size() == 1);
    CHECK(countOf(rhi::describeCommands(*device.submitted()[0]), "DrawIndexed") == 0);
}

TEST_CASE("App: the active scene's Input resource follows the events", "[engine][app][scene]") {
    auto platform = std::make_unique<test::HeadlessPlatform>();
    platform->queueEvent(2, platform::KeyChanged{.key = platform::Key::W, .down = true, .repeat = false});
    platform->queueEvent(4, platform::KeyChanged{.key = platform::Key::W, .down = false, .repeat = false});
    App app({.title = "Input test", .backend = std::nullopt, .maxFrames = 4}, std::move(platform));
    scene::Scene& level = app.scenes().create("level");

    std::vector<std::string> seen;
    level.systems()
        .add(ecs::Phase::Update, "read_input",
             [&](ecs::SystemContext& ctx) {
                 const auto& input = ctx.resource<const platform::Input>();
                 seen.emplace_back(input.wasPressed(platform::Key::W)    ? "pressed"
                                   : input.wasReleased(platform::Key::W) ? "released"
                                   : input.isDown(platform::Key::W)      ? "down"
                                                                         : "up");
             })
        .readsResource<platform::Input>();

    CHECK(app.run(level) == 0);
    CHECK(seen == std::vector<std::string>{"up", "pressed", "down", "released"});
    // Without a device there is no target: nothing is extracted.
    CHECK(level.world().resource<scene::RenderExtraction>().targetSize == UVec2{0U});
}

TEST_CASE("App: steady-state frames of a rendered scene do not allocate",
          "[engine][app][scene][render][allocation]") {
    App app(nullConfig(0), std::make_unique<test::HeadlessPlatform>());
    scene::Scene& level = app.scenes().create("level");
    buildScene(level, whiteTexture(app), 100);
    u64 allocations = 0;
    std::unique_ptr<test::AllocationCounter> counter;
    level.systems().add(ecs::Phase::Last, "count_allocations", [&](ecs::SystemContext&) {
        // Frames 1 to 3 warm up (both frame slots); frames 4 to 10 are counted.
        if (app.frameCount() == 2) {
            counter = std::make_unique<test::AllocationCounter>();
        } else if (app.frameCount() == 9) {
            allocations = counter->count();
            app.quit();
        }
    });

    CHECK(app.run(level) == 0);
    CHECK(allocations == 0);
    CHECK(level.world().resource<scene::RenderExtraction>().packet.sprites.size() ==
          10); // x up to 8.9, half a sprite wide: 0 to 9
}

TEST_CASE("App: a fixed scene resolution sizes extraction and is scaled to the window",
          "[engine][app][scene][render][targets]") {
    AppConfig config = nullConfig(1);
    config.sceneTarget = {.resolution = {320, 180}};
    App app(config, std::make_unique<test::HeadlessPlatform>());
    REQUIRE(app.isInitialized());
    scene::Scene& level = app.scenes().create("level");
    buildScene(level, whiteTexture(app), 1);

    CHECK(app.run(level) == 0);
    // Cameras see the 320x180 scene target, which the composite scales 2x into the 640x360 window.
    const auto& extraction = level.world().resource<scene::RenderExtraction>();
    CHECK(extraction.targetSize == UVec2{320, 180});
    REQUIRE(extraction.packet.views.size() == 1);
    CHECK(extraction.packet.views[0].camera.viewportSize == Vec2{320.0F, 180.0F});
    CHECK(app.renderer().composite({640, 360}).scale == 2.0F);
    const auto& device = static_cast<rhi::null::NullDevice&>(app.device());
    REQUIRE(device.submitted().size() == 1);
    const std::string commands = rhi::describeCommands(*device.submitted()[0]);
    CHECK(commands.find("SetViewport x=0 y=0 width=640 height=360") != std::string::npos);
}

TEST_CASE("App: a camera renders into a render target that a sprite shows",
          "[engine][app][scene][render][targets]") {
    App app(nullConfig(2), std::make_unique<test::HeadlessPlatform>());
    REQUIRE(app.isInitialized());
    scene::Scene& level = app.scenes().create("level");
    buildScene(level, whiteTexture(app), 1);
    const renderer::RenderTargetHandle minimap = *app.renderer().createRenderTarget({.size = {64, 64}});
    const ecs::Entity mapCamera = level.spawn();
    level.add<scene::Transform>(mapCamera);
    level.add<scene::Camera>(mapCamera, scene::Camera{.order = -1, .target = minimap});
    // The minimap on screen.
    const ecs::Entity map = level.spawn();
    level.add<scene::Transform>(map, scene::Transform{.position = {-3.0F, 0.0F, 0.0F}});
    level.add<scene::SpriteRenderer>(map, scene::SpriteRenderer{.renderTarget = minimap});

    CHECK(app.run(level) == 0);
    const auto& extraction = level.world().resource<scene::RenderExtraction>();
    REQUIRE(extraction.packet.views.size() == 2);
    const auto& device = static_cast<rhi::null::NullDevice&>(app.device());
    REQUIRE(device.submitted().size() == 1);
    const std::string commands = rhi::describeCommands(*device.submitted()[0]);
    // Sprites: the minimap's pass, then the scene's; then the composite.
    CHECK(countOf(commands, "BeginRenderPass") == 3);
    CHECK(commands.find(
              std::format("BeginRenderPass color0={}", app.renderer().renderTarget(minimap)->texture)) <
          commands.find("PushDebugGroup \"Composite\""));
}

TEST_CASE("App: creates its renderer with the device, before the first frame", "[engine][app][renderer]") {
    AppConfig config = nullConfig(1);
    config.sceneTarget = {.resolution = UVec2{320, 180}};
    App app(config, std::make_unique<test::HeadlessPlatform>());
    REQUIRE(app.isInitialized());

    // Ready for a game to create camera targets before run(), with the configured scene target.
    CHECK(app.renderer().sceneTarget().resolution == UVec2{320, 180});
    CHECK(app.renderer().createRenderTarget({.size = {64, 64}}).has_value());
}

TEST_CASE("App: a sprite showing a destroyed render target is not drawn", "[engine][app][scene][render]") {
    App app(nullConfig(1), std::make_unique<test::HeadlessPlatform>());
    REQUIRE(app.isInitialized());
    scene::Scene& level = app.scenes().create("level");
    buildScene(level, whiteTexture(app), 1);
    const renderer::RenderTargetHandle gone = *app.renderer().createRenderTarget({.size = {64, 64}});
    app.renderer().destroyRenderTarget(gone);
    const ecs::Entity screen = level.spawn();
    level.add<scene::Transform>(screen);
    level.add<scene::SpriteRenderer>(screen, scene::SpriteRenderer{.renderTarget = gone});

    CHECK(app.run(level) == 0);
    CHECK(level.world().resource<scene::RenderExtraction>().packet.sprites.size() == 1); // only the white one
}

TEST_CASE("App: the console's render.lighting and --set switch the active scene's lights off and on",
          "[engine][app][scene][render]") {
    const std::array argv{"game", "--set", "render.lighting=off"};
    AppConfig config = nullConfig(3);
    config.args = {static_cast<int>(argv.size()), argv.data()};
    App app(config, std::make_unique<test::HeadlessPlatform>());
    REQUIRE(app.isInitialized());
    scene::Scene& level = app.scenes().create("level");
    buildScene(level, whiteTexture(app), 1);
    CHECK(level.world().resource<scene::AmbientLight>().enabled);

    std::vector<bool> enabled;
    CHECK(app.run(level, {.update = [&](App& running, f32) {
                      enabled.push_back(level.world().resource<scene::AmbientLight>().enabled);
                      if (enabled.size() == 2) {
                          CHECK(running.console().execute("render.lighting on").ok);
                      }
                  }}) == 0);

    // Off from the first frame (the flag), then on again after the console command.
    CHECK(enabled == std::vector<bool>{false, false, true});
}

TEST_CASE("App: the console's render.post and --set leave the active scene's effects out of the frame",
          "[engine][app][scene][render]") {
    const std::array argv{"game", "--set", "render.post=off"};
    AppConfig config = nullConfig(2);
    config.args = {static_cast<int>(argv.size()), argv.data()};
    App app(config, std::make_unique<test::HeadlessPlatform>());
    REQUIRE(app.isInitialized());
    scene::Scene& level = app.scenes().create("level");
    buildScene(level, whiteTexture(app), 1);
    level.world().resource<scene::PostProcess>().bloom.enabled = true;

    bool bloomInFirstFrame = true;
    CHECK(app.run(level, {.update = [&](App& running, f32) {
                      if (running.frameCount() == 1) {
                          bloomInFirstFrame =
                              level.world().resource<scene::RenderExtraction>().packet.post.bloom.enabled;
                          CHECK(running.console().execute("render.post on").ok);
                      }
                  }}) == 0);

    // Off in the first frame (the flag), on again in the second after the console command; the scene's own
    // setting never changed.
    CHECK_FALSE(bloomInFirstFrame);
    CHECK(level.world().resource<scene::RenderExtraction>().packet.post.bloom.enabled);
    CHECK(level.world().resource<scene::PostProcess>().bloom.enabled);
}
