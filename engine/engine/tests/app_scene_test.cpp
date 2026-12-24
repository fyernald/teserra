// App with scenes: run(scene) activates it before the first frame, switches requested mid-frame take effect
// at the next frame boundary, only the active scene's Time advances, and the active scene's phases run in
// frame order.

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/random.hpp>
#include <teserra/engine/app.hpp>
#include <teserra/scene/accessibility.hpp>
#include <teserra/scene/physics.hpp>
#include <teserra/scene/scene_fade.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/test/assert.hpp>
#include <teserra/test/log_capture.hpp>
#include <teserra/test/memory_file_system.hpp>

#include "headless_platform.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <format>
#include <limits>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using namespace teserra;
using namespace teserra::engine;
using namespace std::chrono_literals;

namespace {

AppConfig headlessConfig(u64 maxFrames) {
    return {
        .title = "Headless scene test", .backend = std::nullopt, .fixedStep = 10ms, .maxFrames = maxFrames};
}

} // namespace

namespace {

// The first numbers of seed 42, from the reference implementation of teserra::Random's tests.
std::vector<u32> seed42Numbers() {
    return {3497413967U, 1369325940U};
}

std::vector<u32> firstRandomNumbers(AppConfig config, scene::Scene** sceneOut = nullptr) {
    auto platform = std::make_unique<test::HeadlessPlatform>();
    App app(std::move(config), std::move(platform));
    scene::Scene& level = app.scenes().create("level");
    if (sceneOut != nullptr) {
        *sceneOut = &level;
    }
    std::vector<u32> numbers;
    static_cast<void>(app.run(level, {.update = [&](App&, f32) {
                                  numbers.push_back(level.world().resource<Random>().nextU32());
                              }}));
    return numbers;
}

} // namespace

TEST_CASE("App: a scene's Random starts from AppConfig::seed", "[engine][app][scene][random]") {
    AppConfig config = headlessConfig(2);
    config.seed = 42;

    CHECK(firstRandomNumbers(config) == seed42Numbers());
}

TEST_CASE("App: --seed N seeds the run and a bad one fails initialization", "[engine][app][scene][random]") {
    const std::array argv{"game", "--seed", "42"};
    AppConfig config = headlessConfig(2);
    config.args = {static_cast<int>(argv.size()), argv.data()};

    CHECK(firstRandomNumbers(config) == seed42Numbers());

    const std::array bad{"game", "--seed", "many"};
    AppConfig badConfig = headlessConfig(2);
    badConfig.args = {static_cast<int>(bad.size()), bad.data()};
    const test::LogCapture logs;
    App app(badConfig, std::make_unique<test::HeadlessPlatform>());
    CHECK_FALSE(app.isInitialized());
}

TEST_CASE("App: without a seed the clock gives one and the log says how to repeat the run",
          "[engine][app][scene][random]") {
    const test::LogCapture logs;
    auto platform = std::make_unique<test::HeadlessPlatform>();
    App app(headlessConfig(1), std::move(platform));

    REQUIRE(app.isInitialized());
    const std::string expected = std::format("Seed {} (--seed {} repeats the run)", app.seed(), app.seed());
    CHECK(std::ranges::any_of(logs.records(),
                              [&](const test::CapturedLog& record) { return record.message == expected; }));
}

TEST_CASE("App: the same seed in two Apps gives the same numbers in every scene",
          "[engine][app][scene][random]") {
    AppConfig config = headlessConfig(3);
    config.seed = 7;

    CHECK(firstRandomNumbers(config) == firstRandomNumbers(config));
}

TEST_CASE("App: the accessibility settings reach every scene and the console changes them",
          "[engine][app][scene][accessibility]") {
    App app(headlessConfig(2), std::make_unique<test::HeadlessPlatform>());
    scene::Scene& level = app.scenes().create("level");
    app.accessibility() = scene::AccessibilitySettings::reducedMotion();
    std::vector<scene::AccessibilitySettings> seen;

    static_cast<void>(app.run(level, {.update = [&](App& running, f32) {
                                  seen.push_back(level.world().resource<scene::AccessibilitySettings>());
                                  if (seen.size() == 1) {
                                      CHECK(running.console().execute("access.shake 0.5").ok);
                                      CHECK(running.console().execute("access.lens on").ok);
                                      CHECK(running.console().execute("access.contrast on").ok);
                                  }
                              }}));

    REQUIRE(seen.size() == 2);
    CHECK(seen[0] == scene::AccessibilitySettings::reducedMotion());
    CHECK(seen[1].shake == 0.5F);
    CHECK(seen[1].lensEffects);
    CHECK(seen[1].highContrast);
    CHECK(seen[1].flash == 0.25F);
}

TEST_CASE("App: run(scene) activates the scene and switches only at frame boundaries",
          "[engine][app][scene]") {
    auto platform = std::make_unique<test::HeadlessPlatform>();
    test::HeadlessPlatform& headless = *platform;
    headless.setFrameTimes({20ms});
    App app(headlessConfig(4), std::move(platform));
    scene::Scene& menu = app.scenes().create("menu");
    scene::Scene& level = app.scenes().create("level");

    std::vector<std::string> fixedScenes;  // the active scene in each fixed step
    std::vector<std::string> updateScenes; // and in each update
    const auto activeName = [&] { return std::string(app.scenes().active()->name()); };
    const int exitCode =
        app.run(menu, {
                          .fixedUpdate =
                              [&](App&, f32) {
                                  fixedScenes.push_back(activeName());
                                  if (app.frameCount() == 1) {
                                      app.scenes().switchTo(level); // in frame 1's fixed steps
                                  }
                              },
                          .update =
                              [&](App&, f32) {
                                  updateScenes.push_back(activeName());
                                  if (app.frameCount() == 1) {
                                      app.scenes().switchTo(level); // and its update
                                  }
                              },
                      });

    CHECK(exitCode == 0);
    // 20 ms frames, 10 ms steps: two steps per frame. Frame 1 (the second) keeps the menu throughout.
    CHECK(fixedScenes ==
          std::vector<std::string>{"menu", "menu", "menu", "menu", "level", "level", "level", "level"});
    CHECK(updateScenes == std::vector<std::string>{"menu", "menu", "level", "level"});

    // Each scene's Time advanced only while it was active: two frames of 20 ms each.
    CHECK(menu.time().frame() == 2);
    CHECK(menu.time().elapsedSeconds() == Catch::Approx(0.04));
    CHECK(level.time().frame() == 2);
    CHECK(level.time().deltaSeconds() == Catch::Approx(0.02F));
    CHECK(level.time().fixedStepSeconds() == Catch::Approx(0.01F));
}

TEST_CASE("App: run(callbacks) leaves scenes alone", "[engine][app][scene]") {
    App app(headlessConfig(2), std::make_unique<test::HeadlessPlatform>());
    scene::Scene& level = app.scenes().create("level");
    CHECK(app.run() == 0);
    CHECK(app.scenes().active() == nullptr);
    CHECK(level.time().frame() == 0);
}

TEST_CASE("App: the active scene's phases run in frame order", "[engine][app][scene][schedule]") {
    auto platform = std::make_unique<test::HeadlessPlatform>();
    platform->setFrameTimes({25ms});
    App app(headlessConfig(4), std::move(platform));
    scene::Scene& level = app.scenes().create("level");

    std::vector<std::string> log;
    const auto record = [&](ecs::Phase phase) {
        level.systems().add(phase, std::string(ecs::phaseName(phase)),
                            [&log, phase](ecs::SystemContext&) { log.emplace_back(ecs::phaseName(phase)); });
    };
    for (const ecs::Phase phase :
         {ecs::Phase::Startup, ecs::Phase::PreUpdate, ecs::Phase::FixedUpdate, ecs::Phase::Update,
          ecs::Phase::PostUpdate, ecs::Phase::Extract, ecs::Phase::Last}) {
        record(phase);
    }
    std::vector<u32> fixedStepsPerFrame;
    const int exitCode =
        app.run(level, {
                           .fixedUpdate = [&](App&, f32) { log.emplace_back("fixedUpdate"); },
                           .update = [&](App&, f32) { log.emplace_back("update"); },
                       });
    CHECK(exitCode == 0);

    // Split the log into frames at PreUpdate; Startup comes once, before the first.
    REQUIRE_FALSE(log.empty());
    CHECK(log.front() == "Startup");
    std::vector<std::vector<std::string>> frames;
    for (usize i = 1; i < log.size(); ++i) {
        if (log[i] == "PreUpdate") {
            frames.emplace_back();
        }
        REQUIRE_FALSE(frames.empty());
        frames.back().push_back(log[i]);
    }
    REQUIRE(frames.size() == 4);
    for (const std::vector<std::string>& frame : frames) {
        u32 steps = 0;
        for (const std::string& entry : frame) {
            steps += entry == "FixedUpdate" ? 1U : 0U;
        }
        fixedStepsPerFrame.push_back(steps);
        std::vector<std::string> expected{"PreUpdate"};
        for (u32 step = 0; step < steps; ++step) {
            expected.emplace_back("FixedUpdate");
            expected.emplace_back("fixedUpdate");
        }
        expected.insert(expected.end(), {"Update", "update", "PostUpdate", "Extract", "Last"});
        CHECK(frame == expected);
    }
    // 25 ms frames, 10 ms steps: 2, 3 (25 + 5 left over), 2, 3.
    CHECK(fixedStepsPerFrame == std::vector<u32>{2, 3, 2, 3});
}

TEST_CASE("App: a scene's Startup runs the first frame it is active", "[engine][app][scene][schedule]") {
    App app(headlessConfig(3), std::make_unique<test::HeadlessPlatform>());
    scene::Scene& menu = app.scenes().create("menu");
    scene::Scene& level = app.scenes().create("level");
    std::vector<std::string> log;
    menu.systems().add(ecs::Phase::Startup, "menu_startup",
                       [&](ecs::SystemContext&) { log.emplace_back("menu"); });
    level.systems().add(ecs::Phase::Startup, "level_startup",
                        [&](ecs::SystemContext&) { log.emplace_back("level"); });
    menu.systems().add(ecs::Phase::Update, "start_game", [&](ecs::SystemContext&) {
        log.emplace_back("start_game");
        app.scenes().switchTo(level);
    });

    CHECK(app.run(menu) == 0);
    CHECK(log == std::vector<std::string>{"menu", "start_game", "level"});
    CHECK(menu.started());
    CHECK(level.started());
    CHECK(level.time().frame() == 2);
}

#if TESERRA_ENABLE_ASSERTS

TEST_CASE("App: run() with a scene of another App asserts", "[engine][app][scene][validation]") {
    App app(headlessConfig(1), std::make_unique<test::HeadlessPlatform>());
    scene::SceneManager other;
    scene::Scene& foreign = other.create("foreign");
    CHECK(test::requireAssert([&] { static_cast<void>(app.run(foreign)); }).message() ==
          "App::run() needs a scene created with App::scenes()");
}

#endif

TEST_CASE("App: transitionTo fades out, switches in the middle and fades back in",
          "[engine][app][scene][fade]") {
    auto platform = std::make_unique<test::HeadlessPlatform>();
    test::HeadlessPlatform& headless = *platform;
    headless.setFrameTimes({100ms});
    App app(headlessConfig(10), std::move(platform));
    scene::Scene& menu = app.scenes().create("menu");
    scene::Scene& level = app.scenes().create("level");

    std::vector<std::string> names;
    std::vector<f32> amounts; // the fade of the active scene in each update
    bool secondRefused = false;
    const int exitCode = app.run(menu, {.update = [&](App& running, f32) {
                                     scene::Scene* const active = running.scenes().active();
                                     names.emplace_back(active->name());
                                     amounts.push_back(active->world().resource<scene::SceneFade>().amount);
                                     if (running.frameCount() == 0) {
                                         CHECK_FALSE(running.isTransitioning());
                                         CHECK(running.transitionTo(level, {.seconds = 0.7F}));
                                         secondRefused = !running.transitionTo(menu);
                                         CHECK(running.isTransitioning());
                                     }
                                 }});

    CHECK(exitCode == 0);
    CHECK(secondRefused);
    CHECK_FALSE(app.isTransitioning());
    // 0.1 s frames, 0.7 s in all: the covered middle is at 0.35 s, so frame 4 (0.4 s) requests the switch,
    // and it takes effect at the next frame.
    REQUIRE(names.size() == 10);
    CHECK(names[0] == "menu");
    CHECK(names[4] == "menu");
    CHECK(names[5] == "level");
    CHECK(names[9] == "level");
    CHECK(amounts[0] == 0.0F);
    CHECK(amounts[1] == Catch::Approx(0.1F / 0.35F));
    CHECK(amounts[3] == Catch::Approx(0.3F / 0.35F));
    CHECK(amounts[4] == 1.0F); // the last frame of the menu, past the middle: all covered
    CHECK(amounts[5] == Catch::Approx(0.2F / 0.35F)); // the new scene is still partly covered
    CHECK(amounts[6] == Catch::Approx(0.1F / 0.35F));
    CHECK(amounts[7] == 0.0F);
    CHECK(amounts[9] == 0.0F);
}

namespace {

struct Slow {};

// Loads nothing, and only once its gate is open.
class SlowLoader final : public assets::AssetLoader<Slow> {
public:
    explicit SlowLoader(std::mutex& gate) noexcept
        : m_gate(&gate) {}

    [[nodiscard]] std::span<const std::string_view> extensions() const override { return kExtensions; }
    [[nodiscard]] Result<assets::PreparedAsset> prepare(const assets::AssetPrepareContext& /*context*/,
                                                        std::span<const std::byte> /*bytes*/) const override {
        const std::lock_guard held(*m_gate);
        return assets::PreparedAsset{};
    }
    [[nodiscard]] Result<Slow> load(assets::AssetLoadContext& /*context*/,
                                    std::span<const std::byte> /*bytes*/) override {
        return Slow{};
    }

private:
    static constexpr std::array<std::string_view, 1> kExtensions{"slow"};
    std::mutex* m_gate;
};

// An App with 0.1 s frames, the scenes "menu", "loading" and "level", and one slow asset.
struct LoadingApp {
    explicit LoadingApp(u64 frames)
        : app(headlessConfig(frames), makePlatform()),
          menu(app.scenes().create("menu")),
          loading(app.scenes().create("loading")),
          level(app.scenes().create("level")) {
        app.assets().registerLoader<Slow>(std::make_unique<SlowLoader>(gate));
    }

    static std::unique_ptr<test::HeadlessPlatform> makePlatform() {
        auto platform = std::make_unique<test::HeadlessPlatform>();
        platform->setFrameTimes({100ms});
        platform->useFileSystem(std::make_unique<test::MemoryFileSystem>("/game"))
            .addTextFile("/game/assets/a.slow", "");
        return platform;
    }

    std::mutex gate; // before the App, whose loading thread waits for it
    App app;
    scene::Scene& menu;
    scene::Scene& loading;
    scene::Scene& level;
};

} // namespace

TEST_CASE("App: a transition's shape reaches the scene, and uncovers it from the switch on",
          "[engine][app][scene][fade]") {
    auto platform = std::make_unique<test::HeadlessPlatform>();
    platform->setFrameTimes({100ms});
    App app(headlessConfig(8), std::move(platform));
    scene::Scene& menu = app.scenes().create("menu");
    scene::Scene& level = app.scenes().create("level");
    std::vector<scene::SceneFade> fades;
    static_cast<void>(app.run(menu, {.update = [&](App& running, f32) {
                                  fades.push_back(
                                      running.scenes().active()->world().resource<scene::SceneFade>());
                                  if (running.frameCount() == 0) {
                                      CHECK(running.transitionTo(level, {.seconds = 0.6F,
                                                                         .shape = scene::FadeShape::Wipe,
                                                                         .direction = {0.0F, 1.0F},
                                                                         .center = {0.25F, 0.75F},
                                                                         .softness = 0.3F}));
                                  }
                              }}));
    REQUIRE(fades.size() == 8);
    CHECK(fades[0].shape == scene::FadeShape::Fade); // before the transition
    CHECK(fades[1].shape == scene::FadeShape::Wipe);
    CHECK(fades[1].direction == Vec2{0.0F, 1.0F});
    CHECK(fades[1].center == Vec2{0.25F, 0.75F});
    CHECK(fades[1].softness == 0.3F);
    CHECK_FALSE(fades[1].uncover);
    CHECK(fades[1].amount > 0.0F);
    CHECK(fades[5].uncover); // the level
    CHECK(fades[5].amount > 0.0F);
    CHECK(fades[5].amount < 1.0F);
    CHECK(fades[7].amount == 0.0F);
    CHECK(fades[7].shape == scene::FadeShape::Fade); // over
}

TEST_CASE("App: a transition in the shape of a picture, and a fade while the picture is not loaded",
          "[engine][app][scene][fade]") {
    const bool loaded = GENERATE(true, false);
    auto platform = std::make_unique<test::HeadlessPlatform>();
    platform->setFrameTimes({100ms});
    AppConfig config = headlessConfig(8);
    config.backend = rhi::Backend::Null;
    App app(std::move(config), std::move(platform));
    scene::Scene& menu = app.scenes().create("menu");
    scene::Scene& level = app.scenes().create("level");
    std::vector<scene::SceneFade> fades;
    static_cast<void>(
        app.run(menu, {.update = [&](App& running, f32) {
                    fades.push_back(running.scenes().active()->world().resource<scene::SceneFade>());
                    if (running.frameCount() == 0) {
                        // The transition keeps the picture: no other handle to it is left.
                        const std::array<std::byte, 8> texels{};
                        assets::Asset<renderer::Texture> picture;
                        if (loaded) {
                            picture = running.assets().load<renderer::Texture>("game://curtain", [&] {
                                return renderer::Texture::create(running.device(), {2, 1}, texels,
                                                                 rhi::Format::Rgba8Unorm);
                            });
                            REQUIRE(picture.isLoaded());
                        }
                        const bool started = running.transitionTo(level, {.seconds = 0.6F,
                                                                          .shape = scene::FadeShape::Picture,
                                                                          .picture = std::move(picture)});
                        CHECK(started);
                    }
                }}));
    REQUIRE(fades.size() == 8);
    for (const usize frame : {usize{1}, usize{5}}) { // in the menu, and in the level
        CHECK(fades[frame].shape == (loaded ? scene::FadeShape::Picture : scene::FadeShape::Fade));
        CHECK(fades[frame].picture.isNull() == !loaded);
        CHECK(fades[frame].pictureSrgb == !loaded);
        CHECK(fades[frame].amount > 0.0F);
    }
    CHECK(fades[7].picture.isNull());
}

TEST_CASE("App: a loading screen stays until the assets are loaded", "[engine][app][scene][fade][async]") {
    LoadingApp fixture(200);
    std::unique_lock held(fixture.gate);
    assets::Asset<Slow> asset;
    std::vector<std::string> names;
    u32 shown = 0;
    static_cast<void>(
        fixture.app.run(fixture.menu, {.update = [&](App& running, f32) {
                            const scene::Scene& active = *running.scenes().active();
                            if (names.empty() || names.back() != active.name()) {
                                names.emplace_back(active.name());
                            }
                            if (running.frameCount() == 0) {
                                asset = running.assets().loadAsync<Slow>("assets://a.slow");
                                CHECK(running.transitionTo(fixture.level, {.seconds = 0.4F,
                                                                           .loadingScreen = &fixture.loading,
                                                                           .minLoadingSeconds = 1.0F}));
                                CHECK_FALSE(running.isShowingLoadingScreen());
                            }
                            if (running.isShowingLoadingScreen()) {
                                CHECK(&active == &fixture.loading);
                                CHECK(active.world().resource<scene::SceneFade>().amount == 0.0F);
                                CHECK(running.isTransitioning());
                                // Longer than the minimum of ten frames: it is the asset it waits for.
                                if (++shown == 20) {
                                    CHECK_FALSE(asset.isReady());
                                    held.unlock();
                                    running.assets().waitForLoads();
                                }
                            }
                            if (&active == &fixture.level) {
                                CHECK(asset.isLoaded());
                                if (!running.isTransitioning()) {
                                    running.quit();
                                }
                            }
                        }}));
    CHECK(names == std::vector<std::string>{"menu", "loading", "level"});
    CHECK(shown >= 20);
    CHECK(shown <= 21);
    CHECK_FALSE(fixture.app.isTransitioning());
}

TEST_CASE("App: a loading screen stays for its minimum, and is skipped when nothing is loading",
          "[engine][app][scene][fade][async]") {
    const bool loads = GENERATE(true, false);
    LoadingApp fixture(60);
    std::unique_lock held(fixture.gate);
    assets::Asset<Slow> asset;
    std::vector<std::string> names;
    u32 shown = 0;
    static_cast<void>(
        fixture.app.run(fixture.menu, {.update = [&](App& running, f32) {
                            const scene::Scene& active = *running.scenes().active();
                            if (names.empty() || names.back() != active.name()) {
                                names.emplace_back(active.name());
                            }
                            if (running.frameCount() == 0) {
                                if (loads) {
                                    asset = running.assets().loadAsync<Slow>("assets://a.slow");
                                }
                                CHECK(running.transitionTo(fixture.level, {.seconds = 0.4F,
                                                                           .loadingScreen = &fixture.loading,
                                                                           .minLoadingSeconds = 0.95F}));
                            }
                            if (held.owns_lock() && &active == &fixture.loading) {
                                held.unlock();
                                running.assets().waitForLoads(); // loaded before the screen is fully visible
                            }
                            shown += running.isShowingLoadingScreen() ? 1U : 0U;
                        }}));
    if (loads) {
        CHECK(names == std::vector<std::string>{"menu", "loading", "level"});
        CHECK(shown == 10); // of 0.1 s
    } else {
        CHECK(names == std::vector<std::string>{"menu", "level"});
        CHECK(shown == 0);
    }
    CHECK_FALSE(fixture.app.isTransitioning());
}

TEST_CASE("App: a loading screen destroyed before it shows is skipped", "[engine][app][scene][fade][async]") {
    LoadingApp fixture(12);
    std::unique_lock held(fixture.gate);
    assets::Asset<Slow> asset;
    static_cast<void>(
        fixture.app.run(fixture.menu, {.update = [&](App& running, f32) {
                            if (running.frameCount() == 0) {
                                asset = running.assets().loadAsync<Slow>("assets://a.slow");
                                CHECK(running.transitionTo(
                                    fixture.level, {.seconds = 0.4F, .loadingScreen = &fixture.loading}));
                                running.scenes().destroy(fixture.loading);
                            }
                        }}));
    CHECK(fixture.app.scenes().active() == &fixture.level);
    CHECK_FALSE(fixture.app.isTransitioning());
}

#if TESERRA_ENABLE_ASSERTS

TEST_CASE("App: the next scene cannot be its own loading screen", "[engine][app][scene][fade][validation]") {
    App app(headlessConfig(1), std::make_unique<test::HeadlessPlatform>());
    scene::Scene& level = app.scenes().create("level");
    CHECK(test::requireAssert([&] {
              static_cast<void>(app.transitionTo(level, {.loadingScreen = &level}));
          }).message() == "The loading screen of transitionTo() is another scene of scenes()");
}

#endif

TEST_CASE("App: a transition lasts at least kMinTransitionSeconds", "[engine][app][scene][fade]") {
    // ADR-0037: a fade out and back in is one flash over the whole picture, so none is shorter than a third
    // of a second, whatever the game asks for.
    const f32 asked = GENERATE(0.0F, 0.05F, -1.0F, std::numeric_limits<f32>::quiet_NaN());
    auto platform = std::make_unique<test::HeadlessPlatform>();
    test::HeadlessPlatform& headless = *platform;
    headless.setFrameTimes({100ms});
    App app(headlessConfig(6), std::move(platform));
    scene::Scene& menu = app.scenes().create("menu");
    scene::Scene& level = app.scenes().create("level");

    std::vector<std::string> names;
    std::vector<f32> amounts;
    const int exitCode = app.run(menu, {.update = [&](App& running, f32) {
                                     scene::Scene* const active = running.scenes().active();
                                     names.emplace_back(active->name());
                                     amounts.push_back(active->world().resource<scene::SceneFade>().amount);
                                     if (running.frameCount() == 0) {
                                         CHECK(running.transitionTo(level, {.seconds = asked}));
                                     }
                                 }});

    CHECK(exitCode == 0);
    // 0.1 s frames and a third of a second in all: the middle is at 0.167 s, so frame 2 (0.2 s) requests the
    // switch, and the fade ends at frame 4 (0.4 s).
    REQUIRE(names.size() == 6);
    CHECK(names[2] == "menu");
    CHECK(names[3] == "level");
    CHECK(amounts[1] == Catch::Approx(0.1F / (kMinTransitionSeconds * 0.5F)));
    CHECK(amounts[3] == Catch::Approx((kMinTransitionSeconds - 0.3F) / (kMinTransitionSeconds * 0.5F)));
    CHECK(amounts[4] == 0.0F);
    CHECK_FALSE(app.isTransitioning());
}

TEST_CASE("fadeAmount: up over the first half, down over the second, nothing outside", "[scene][fade]") {
    CHECK(scene::fadeAmount(0.0F, 1.0F) == 0.0F);
    CHECK(scene::fadeAmount(0.25F, 1.0F) == Catch::Approx(0.5F));
    CHECK(scene::fadeAmount(0.5F, 1.0F) == Catch::Approx(1.0F));
    CHECK(scene::fadeAmount(0.75F, 1.0F) == Catch::Approx(0.5F));
    CHECK(scene::fadeAmount(1.0F, 1.0F) == 0.0F);
    CHECK(scene::fadeAmount(2.0F, 1.0F) == 0.0F);
    CHECK(scene::fadeAmount(-1.0F, 1.0F) == 0.0F);
    CHECK(scene::fadeAmount(0.5F, 0.0F) == 0.0F);
}

TEST_CASE("App: a falling body is drawn further down in every frame of a fast display",
          "[engine][app][scene][physics]") {
    // 144 Hz with 60 steps a second: most frames have no step.
    auto platform = std::make_unique<test::HeadlessPlatform>();
    platform->setFrameTimes({6'944'444ns});
    AppConfig config = headlessConfig(144);
    config.fixedStep = platform::FixedStepAccumulator::kDefaultStep;
    App app(std::move(config), std::move(platform));
    scene::Scene& level = app.scenes().create("level");
    const ecs::Entity crate = level.spawn();
    level.add<scene::Transform>(crate);
    level.add<scene::RigidBody2D>(crate);
    level.add<scene::Collider2D>(crate);

    std::vector<f32> drawn;     // where each frame shows it
    std::vector<f32> simulated; // where its Transform is
    level.systems()
        .add(ecs::Phase::Last, "record",
             [&](ecs::SystemContext& context) {
                 drawn.push_back(context.tryGet<const scene::GlobalTransform>(crate)->translation().y);
                 simulated.push_back(context.tryGet<const scene::Transform>(crate)->position.y);
             })
        .reads<scene::GlobalTransform>()
        .reads<scene::Transform>();
    REQUIRE(app.run(level) == 0);

    REQUIRE(drawn.size() == 144);
    const auto still = [](const std::vector<f32>& heights) {
        // The first steps are left out: they start from rest.
        return std::ranges::adjacent_find(heights.begin() + 6, heights.end(), std::ranges::less_equal{}) !=
               heights.end();
    };
    CHECK_FALSE(still(drawn));
    CHECK(still(simulated));
    CHECK(drawn.back() < -4.0F);
    CHECK(drawn.back() >= simulated.back()); // never ahead of the simulation
}
