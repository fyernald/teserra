// The App's platform services (ADR-0046, #608): none by default, the ones a game adds updated each frame and
// reached from scenes through the GameServices resource, and an open overlay that stops game time, fixed
// steps and held keys while frames go on; a prompt's glyph is the service's picture as a texture.

#include <teserra/engine/app.hpp>
#include <teserra/platform/services.hpp>
#include <teserra/test/log_capture.hpp>
#include <teserra/test/memory_file_system.hpp>
#include <teserra/test/png.hpp>

#include "headless_platform.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <memory>
#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::engine;

namespace {

AppConfig headlessConfig(u32 frames) {
    return {.title = "Services test", .backend = std::nullopt, .maxFrames = frames};
}

usize countOf(std::span<const std::string> calls, std::string_view call) {
    return static_cast<usize>(std::ranges::count(calls, call));
}

} // namespace

TEST_CASE("App: without services, every call does nothing and scenes reach the set",
          "[engine][app][services]") {
    App app(headlessConfig(2), std::make_unique<test::HeadlessPlatform>());
    REQUIRE(app.isInitialized());
    scene::Scene& level = app.scenes().create("level");
    std::vector<platform::Services*> seen;
    level.systems()
        .add(ecs::Phase::Update, "unlock",
             [&](ecs::SystemContext& ctx) {
                 platform::Services* const services = ctx.resource<platform::GameServices>().services;
                 seen.push_back(services);
                 services->unlockAchievement("ACH_WIN");
             })
        .writesResource<platform::GameServices>();

    CHECK(app.run(level) == 0);

    CHECK(seen == std::vector<platform::Services*>{&app.services(), &app.services()});
    CHECK(app.services().services().empty());
    CHECK(app.services().status() == platform::ServiceStatus::Offline);
    CHECK_FALSE(app.isOverlayPaused());
}

TEST_CASE("App: a service the game adds is updated each frame and reached from scenes",
          "[engine][app][services]") {
    App app(headlessConfig(3), std::make_unique<test::HeadlessPlatform>());
    REQUIRE(app.isInitialized());
    auto owned = std::make_unique<platform::FakeServices>();
    platform::FakeServices& fake = *owned;
    app.services().add(std::move(owned));
    scene::Scene& level = app.scenes().create("level");
    level.systems()
        .add(ecs::Phase::Update, "unlock",
             [&](ecs::SystemContext& ctx) {
                 if (app.frameCount() == 1) {
                     ctx.resource<platform::GameServices>().services->unlockAchievement("ACH_WIN");
                 }
             })
        .writesResource<platform::GameServices>();

    CHECK(app.run(level) == 0);

    CHECK(countOf(fake.calls(), "update") == 3);
    CHECK(countOf(fake.calls(), "unlockAchievement ACH_WIN") == 1);
    CHECK(app.services().isAchievementUnlocked("ACH_WIN") == true);
}

TEST_CASE("App: an open overlay stops game time and fixed steps, and releases held keys",
          "[engine][app][services]") {
    auto headless = std::make_unique<test::HeadlessPlatform>();
    headless->setFrameTimes({std::chrono::milliseconds{20}});
    headless->queueEvent(1, platform::KeyChanged{.key = platform::Key::Space, .down = true, .repeat = false});
    App app(headlessConfig(6), std::move(headless));
    REQUIRE(app.isInitialized());
    auto owned = std::make_unique<platform::FakeServices>();
    platform::FakeServices& fake = *owned;
    app.services().add(std::move(owned));

    scene::Scene& level = app.scenes().create("level");
    struct Frame {
        f32 delta = 0.0F;
        bool paused = false;
        bool spaceDown = false;
        usize events = 0;
    };
    std::vector<Frame> frames;
    std::vector<u64> fixedFrames;
    level.systems().add(ecs::Phase::FixedUpdate, "count",
                        [&](ecs::SystemContext&) { fixedFrames.push_back(app.frameCount()); });
    level.systems()
        .add(ecs::Phase::Update, "record",
             [&](ecs::SystemContext& ctx) {
                 frames.push_back(
                     {.delta = level.time().deltaSeconds(),
                      .paused = app.isOverlayPaused(),
                      .spaceDown = ctx.resource<const platform::Input>().isDown(platform::Key::Space),
                      .events = app.serviceEvents().size()});
                 // The overlay opens during frame 1 and closes during frame 3; the App sees each the frame
                 // after.
                 if (app.frameCount() == 1) {
                     fake.setOverlayActive(true);
                 } else if (app.frameCount() == 3) {
                     fake.setOverlayActive(false);
                 }
             })
        .readsResource<platform::Input>();

    CHECK(app.run(level) == 0);

    REQUIRE(frames.size() == 6);
    CHECK(frames[1].spaceDown);
    CHECK_FALSE(frames[1].paused);
    CHECK(frames[1].delta > 0.0F);
    for (const usize frame : {2U, 3U}) {
        CHECK(frames[frame].paused);
        CHECK(frames[frame].delta == 0.0F);
    }
    CHECK(frames[2].events == 1);
    CHECK_FALSE(frames[2].spaceDown); // released when the overlay opened, though no key came up
    CHECK_FALSE(frames[4].paused);
    CHECK(frames[4].delta > 0.0F);
    CHECK(frames[4].events == 1);
    CHECK(std::ranges::none_of(fixedFrames, [](u64 frame) { return frame == 2 || frame == 3; }));
    CHECK(std::ranges::any_of(fixedFrames, [](u64 frame) { return frame == 4 || frame == 5; }));
}

TEST_CASE("App: an overlay does not pause the game when the game asks not to", "[engine][app][services]") {
    AppConfig config = headlessConfig(4);
    config.services.pauseOnOverlay = false;
    App app(config, std::make_unique<test::HeadlessPlatform>());
    REQUIRE(app.isInitialized());
    auto owned = std::make_unique<platform::FakeServices>();
    owned->setOverlayActive(true);
    app.services().add(std::move(owned));
    scene::Scene& level = app.scenes().create("level");
    std::vector<f32> deltas;
    level.systems().add(ecs::Phase::Update, "record",
                        [&](ecs::SystemContext&) { deltas.push_back(level.time().deltaSeconds()); });

    CHECK(app.run(level) == 0);

    CHECK(app.services().isOverlayActive());
    CHECK_FALSE(app.isOverlayPaused());
    CHECK(std::ranges::all_of(deltas, [](f32 delta) { return delta > 0.0F; }));
}

TEST_CASE("App: without the Steam library next to the executable, the game runs without Steam",
          "[engine][app][services]") {
    const test::LogCapture logs;
    AppConfig config = headlessConfig(1);
    config.services.steamAppId = 480;
    App app(config, std::make_unique<test::HeadlessPlatform>());
    REQUIRE(app.isInitialized());

    CHECK(app.services().find("steam") == nullptr);
    CHECK(std::ranges::any_of(logs.records(), [](const test::CapturedLog& record) {
        return record.level == LogLevel::Info &&
               record.message.find("Running without Steam") != std::string::npos;
    }));
    CHECK(std::ranges::none_of(logs.records(), [](const test::CapturedLog& record) {
        return record.level == LogLevel::Warn && record.message.find("Steam") != std::string::npos;
    }));
}

TEST_CASE("App: the achievements file is read and its rules unlock an achievement once its stat is reached",
          "[engine][app][services]") {
    auto headless = std::make_unique<test::HeadlessPlatform>();
    test::MemoryFileSystem& files =
        headless->useFileSystem(std::make_unique<test::MemoryFileSystem>("/game"));
    files.addTextFile("/game/assets/game.tachieve", R"({"version": 1, "stats": [{"id": "goblins"}],
      "achievements": [{"id": "ACH_FIVE", "name": "Five goblins", "unlock": {"stat": "goblins", "atLeast": 5}}]})");
    AppConfig config = headlessConfig(4);
    config.crashReports = false;
    config.services.achievementsFile = "assets://game.tachieve";
    App app(config, std::move(headless));
    REQUIRE(app.isInitialized());
    REQUIRE(app.achievements().findAchievement("ACH_FIVE") != nullptr);
    auto owned = std::make_unique<platform::FakeServices>();
    platform::FakeServices& fake = *owned;
    app.services().add(std::move(owned));
    scene::Scene& level = app.scenes().create("level");
    std::vector<bool> unlocked;
    level.systems()
        .add(ecs::Phase::Update, "count",
             [&](ecs::SystemContext& ctx) {
                 platform::Services& services = *ctx.resource<platform::GameServices>().services;
                 unlocked.push_back(services.isAchievementUnlocked("ACH_FIVE") == true);
                 services.setStat("goblins", static_cast<i32>(app.frameCount()) * 3);
             })
        .writesResource<platform::GameServices>();

    CHECK(app.run(level) == 0);

    // 0, 3, then 6 goblins in frame 2: unlocked after that frame's updates.
    CHECK(unlocked == std::vector<bool>{false, false, false, true});
    CHECK(countOf(fake.calls(), "unlockAchievement ACH_FIVE") == 1);
    CHECK(fake.storeCount() == 1);
}

TEST_CASE("App: an achievements file that cannot be used is logged and ignored", "[engine][app][services]") {
    const test::LogCapture logs;
    auto headless = std::make_unique<test::HeadlessPlatform>();
    test::MemoryFileSystem& files =
        headless->useFileSystem(std::make_unique<test::MemoryFileSystem>("/game"));
    files.addTextFile("/game/assets/game.tachieve", R"({"version": 9})");
    AppConfig config = headlessConfig(1);
    config.crashReports = false;
    config.services.achievementsFile = "assets://game.tachieve";
    App app(config, std::move(headless));
    REQUIRE(app.isInitialized());

    CHECK(app.achievements().achievements().empty());
    CHECK(std::ranges::any_of(logs.records(), [](const test::CapturedLog& record) {
        return record.level == LogLevel::Warn && record.message.find("game.tachieve") != std::string::npos;
    }));
}

TEST_CASE("App: a Discord application id adds Discord, offline while Discord does not run",
          "[engine][app][services]") {
    AppConfig config = headlessConfig(2);
    config.services.discordApplicationId = "1234";
    App app(config, std::make_unique<test::HeadlessPlatform>());
    REQUIRE(app.isInitialized());
    REQUIRE(app.services().find("discord") != nullptr);

    app.services().setPresence({.state = "Menu"});
    CHECK(app.run() == 0);
    CHECK(app.services().find("discord")->status() == platform::ServiceStatus::Offline);
}

TEST_CASE("App: a prompt's glyph is the service's picture loaded as a texture, once",
          "[engine][app][services]") {
    auto headless = std::make_unique<test::HeadlessPlatform>();
    test::MemoryFileSystem& files =
        headless->useFileSystem(std::make_unique<test::MemoryFileSystem>("/game"));
    constexpr std::array<u8, 16> kTexels{255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255};
    files.addFile("/steam/glyphs/a.png", test::writePng(2, 2, test::PngColor::Rgba, kTexels));
    AppConfig config{
        .title = "Glyph test", .backend = rhi::Backend::Null, .maxFrames = 1, .crashReports = false};
    const test::LogCapture logs; // the missing file's error
    App app(config, std::move(headless));
    REQUIRE(app.isInitialized());
    auto owned = std::make_unique<platform::FakeServices>("steam");
    owned->setGlyphPath(platform::GamepadButton::South, "/steam/glyphs/a.png");
    owned->setGlyphPath(platform::GamepadButton::North, "/steam/glyphs/missing.png");
    app.services().add(std::move(owned));

    platform::Input input;
    platform::InputActions actions;
    const platform::ActionId jump =
        actions.addButton("jump", {platform::Key::Space, platform::GamepadButton::South});
    const platform::ActionId use = actions.addButton("use", {platform::GamepadButton::North});
    CHECK(app.promptGlyph(actions, jump).isNull()); // on the keyboard and mouse

    input.beginFrame();
    input.processEvent(platform::GamepadConnectionChanged{.gamepad = 0, .connected = true});
    input.processEvent(
        platform::GamepadButtonChanged{.gamepad = 0, .button = platform::GamepadButton::East, .down = true});
    actions.update(input);
    REQUIRE(actions.lastDevice() == platform::InputDevice::Gamepad);

    const assets::Asset<renderer::Texture> glyph = app.promptGlyph(actions, jump);
    REQUIRE(glyph.isLoaded());
    CHECK(glyph.get().size() == UVec2{2, 2});
    CHECK(app.promptGlyph(actions, jump).handle() == glyph.handle()); // the same asset again
    CHECK_FALSE(app.promptGlyph(actions, use).isLoaded());            // a file that does not load
}

TEST_CASE("App: the presence file is filled from the values the game sets and sent when one changes",
          "[engine][app][services]") {
    auto headless = std::make_unique<test::HeadlessPlatform>();
    test::MemoryFileSystem& files =
        headless->useFileSystem(std::make_unique<test::MemoryFileSystem>("/game"));
    files.addTextFile("/game/assets/game.tpresence",
                      R"({"version": 1, "state": "Level {level}", "details": "{goblins} goblins left",
                          "elapsed": true})");
    AppConfig config = headlessConfig(5);
    config.crashReports = false;
    config.services.presenceFile = "assets://game.tpresence";
    App app(config, std::move(headless));
    REQUIRE(app.isInitialized());
    auto owned = std::make_unique<platform::FakeServices>();
    platform::FakeServices& fake = *owned;
    app.services().add(std::move(owned));
    app.presence().set("level", 1);
    scene::Scene& level = app.scenes().create("level");
    std::vector<std::string> shown;
    level.systems()
        .add(ecs::Phase::Update, "goblins",
             [&](ecs::SystemContext& ctx) {
                 shown.push_back(fake.presence() ? fake.presence()->details : "none");
                 // 12 goblins from frame 1 on, the same value again after that.
                 ctx.resource<platform::GameServices>().presence->set("goblins",
                                                                      app.frameCount() == 0 ? 0 : 12);
             })
        .writesResource<platform::GameServices>();

    CHECK(app.run(level) == 0);

    CHECK(shown == std::vector<std::string>{"none", "0 goblins left", "12 goblins left", "12 goblins left",
                                            "12 goblins left"});
    REQUIRE(fake.presence().has_value());
    const platform::Presence sent = fake.presence().value_or(platform::Presence{});
    CHECK(sent.state == "Level 1");
    CHECK(sent.startSeconds.has_value());
    CHECK(countOf(fake.calls(), "setPresence Level 1") == 2); // once at the start, once for the 12 goblins
}

TEST_CASE("App: a presence file that cannot be used is logged and ignored", "[engine][app][services]") {
    const test::LogCapture logs;
    auto headless = std::make_unique<test::HeadlessPlatform>();
    test::MemoryFileSystem& files =
        headless->useFileSystem(std::make_unique<test::MemoryFileSystem>("/game"));
    files.addTextFile("/game/assets/game.tpresence", R"({"version": 1, "state": 3})");
    AppConfig config = headlessConfig(2);
    config.crashReports = false;
    config.services.presenceFile = "assets://game.tpresence";
    App app(config, std::move(headless));
    REQUIRE(app.isInitialized());
    auto owned = std::make_unique<platform::FakeServices>();
    platform::FakeServices& fake = *owned;
    app.services().add(std::move(owned));

    CHECK(app.run(app.scenes().create("level")) == 0);

    CHECK_FALSE(fake.presence().has_value());
    CHECK(std::ranges::any_of(logs.records(), [](const test::CapturedLog& record) {
        return record.level == LogLevel::Warn && record.message.find("game.tpresence") != std::string::npos;
    }));
}
