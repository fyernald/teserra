#include <teserra/engine/app.hpp>

#include <teserra/core/job_system.hpp>
#include <teserra/core/log.hpp>
#include <teserra/core/profiler.hpp>
#include <teserra/platform/file_system.hpp>
#include <teserra/scene/ui_theme.hpp>
#include <teserra/test/assert.hpp>
#include <teserra/test/log_capture.hpp>

#include "headless_platform.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

using namespace teserra;
using namespace teserra::engine;
using namespace std::chrono_literals;

namespace {

AppConfig headlessConfig() {
    return {.title = "Headless test", .backend = std::nullopt};
}

// An App on a headless platform; `headless` stays valid while the App lives.
struct HeadlessApp {
    explicit HeadlessApp(AppConfig config = headlessConfig(), test::Journal* journal = nullptr)
        : HeadlessApp(std::move(config), std::make_unique<test::HeadlessPlatform>(journal)) {}

    HeadlessApp(AppConfig config, std::unique_ptr<test::HeadlessPlatform> platform)
        : headless(*platform), app(std::move(config), std::move(platform)) {}

    test::HeadlessPlatform& headless;
    App app;
};

// Fixed steps run in each frame, recorded by update().
struct StepCounter {
    std::vector<u32> stepsPerFrame;
    u32 steps = 0;

    AppCallbacks callbacks() {
        return {
            .fixedUpdate = [this](App&, f32) { ++steps; },
            .update =
                [this](App&, f32) {
                    stepsPerFrame.push_back(steps);
                    steps = 0;
                },
        };
    }
};

} // namespace

TEST_CASE("App: runs fixed and variable updates for scripted frame times", "[engine][app]") {
    AppConfig config = headlessConfig();
    config.fixedStep = 10ms;
    config.maxFrames = 4;
    HeadlessApp fixture{config};
    fixture.headless.setFrameTimes({25ms});
    std::vector<f32> deltas;
    std::vector<f32> stepLengths;

    const int exitCode = fixture.app.run({
        .fixedUpdate = [&](App&, f32 stepSeconds) { stepLengths.push_back(stepSeconds); },
        .update = [&](App&, f32 deltaSeconds) { deltas.push_back(deltaSeconds); },
    });

    CHECK(exitCode == 0);
    CHECK(fixture.app.frameCount() == 4);
    CHECK(fixture.headless.polls() == 4);
    REQUIRE(deltas.size() == 4);
    for (const f32 delta : deltas) {
        CHECK(delta == Catch::Approx(0.025F));
    }
    // 100 ms of frames is exactly 10 steps of 10 ms.
    REQUIRE(stepLengths.size() == 10);
    CHECK(std::ranges::all_of(stepLengths, [](f32 step) { return step == Catch::Approx(0.01F); }));
}

TEST_CASE("App: fixed steps carry over between frames", "[engine][app]") {
    AppConfig config = headlessConfig();
    config.fixedStep = 10ms;
    config.maxFrames = 4;
    HeadlessApp fixture{config};
    fixture.headless.setFrameTimes({25ms});
    StepCounter counter;

    static_cast<void>(fixture.app.run(counter.callbacks()));

    CHECK(counter.stepsPerFrame == std::vector<u32>{2, 3, 2, 3});
}

TEST_CASE("App: a stall runs at most maxFixedStepsPerFrame steps and warns", "[engine][app]") {
    AppConfig config = headlessConfig();
    config.fixedStep = 10ms;
    config.maxFixedStepsPerFrame = 5;
    config.maxFrames = 3;
    HeadlessApp fixture{config};
    fixture.headless.setFrameTimes({16ms, 1s, 16ms});
    StepCounter counter;
    const test::LogCapture logs;

    static_cast<void>(fixture.app.run(counter.callbacks()));

    // 16 ms -> 1 step (6 ms left); 1006 ms -> 100 due, 5 run; 22 ms -> 2.
    CHECK(counter.stepsPerFrame == std::vector<u32>{1, 5, 2});
    const auto warning = std::ranges::find_if(logs.records(), [](const test::CapturedLog& record) {
        return record.level == LogLevel::Warn && record.category == LogCategory::App;
    });
    REQUIRE(warning != logs.records().end());
    CHECK(warning->message == "Frame took 1000 ms: skipped 95 fixed steps to catch up");
}

TEST_CASE("App: --frames N stops after N frames, other arguments are left alone", "[engine][app]") {
    const std::array argv{"game", "--level", "2", "--frames", "3"};
    AppConfig config = headlessConfig();
    config.args = {static_cast<int>(argv.size()), argv.data()};
    HeadlessApp fixture{config};
    int updates = 0;

    const int exitCode = fixture.app.run({.update = [&](App&, f32) { ++updates; }});

    CHECK(exitCode == 0);
    CHECK(updates == 3);
    CHECK(fixture.app.frameCount() == 3);
    CHECK(fixture.app.config().maxFrames == 3);
    CHECK(fixture.headless.lastWindowDesc().visible);
}

TEST_CASE("App: --frame-time makes every frame last that long, whatever the clock says", "[engine][app]") {
    const std::array argv{"game", "--frame-time", "220", "--frames", "4"};
    AppConfig config = headlessConfig();
    config.args = {static_cast<int>(argv.size()), argv.data()};
    HeadlessApp fixture{config};
    std::vector<f32> deltas;
    f64 gameTime = 0.0;
    scene::Scene& level = fixture.app.scenes().create("level");
    level.systems()
        .add(ecs::Phase::Update, "time",
             [&](ecs::SystemContext& ctx) {
                 deltas.push_back(ctx.resource<const scene::Time>().deltaSeconds());
                 gameTime = ctx.resource<const scene::Time>().elapsedSeconds();
             })
        .readsResource<scene::Time>();

    CHECK(fixture.app.run(level) == 0);

    CHECK(fixture.app.config().frameTime == std::chrono::milliseconds{220});
    REQUIRE(deltas.size() == 4);
    for (const f32 delta : deltas) {
        CHECK(delta == Catch::Approx(0.22F));
    }
    CHECK(gameTime == Catch::Approx(0.88));
}

TEST_CASE("App: a malformed --frame-time fails initialization", "[engine][app]") {
    const auto badArguments = GENERATE(std::vector<const char*>{"game", "--frame-time", "slow"},
                                       std::vector<const char*>{"game", "--frame-time", "0"},
                                       std::vector<const char*>{"game", "--frame-time"});
    AppConfig config = headlessConfig();
    config.args = {static_cast<int>(badArguments.size()), badArguments.data()};
    const test::LogCapture logs;
    const HeadlessApp fixture{config};

    CHECK_FALSE(fixture.app.isInitialized());
    REQUIRE(fixture.app.initError() != nullptr);
    CHECK(fixture.app.initError()->code == ErrorCode::InvalidArgument);
    CHECK(fixture.app.initError()->message.find("--frame-time") != std::string::npos);
}

TEST_CASE("App: --hidden-window creates an invisible window", "[engine][app]") {
    const std::array argv{"game", "--hidden-window"};
    AppConfig config = headlessConfig();
    config.title = "Hidden";
    config.windowSize = {640, 360};
    config.args = {static_cast<int>(argv.size()), argv.data()};

    const HeadlessApp fixture{config};

    REQUIRE(fixture.app.isInitialized());
    const platform::WindowDesc& desc = fixture.headless.lastWindowDesc();
    CHECK_FALSE(desc.visible);
    CHECK(desc.title == "Hidden");
    CHECK(desc.size == UVec2{640, 360});
    CHECK(desc.graphicsApi == platform::GraphicsApi::None);
}

TEST_CASE("App: --fullscreen starts the window fullscreen, and AppConfig::windowMode does the same",
          "[engine][app]") {
    const std::array argv{"game", "--fullscreen"};
    AppConfig flagged = headlessConfig();
    flagged.args = {static_cast<int>(argv.size()), argv.data()};
    AppConfig configured = headlessConfig();
    configured.windowMode = platform::WindowMode::ExclusiveFullscreen;
    configured.windowModeOptions = {.monitor = 1U, .videoMode = {.size = {1280U, 720U}, .refreshRate = 60U}};

    const HeadlessApp withFlag{flagged};
    const HeadlessApp withConfig{configured};

    REQUIRE(withFlag.app.isInitialized());
    CHECK(withFlag.headless.lastWindowDesc().mode == platform::WindowMode::Fullscreen);
    REQUIRE(withConfig.app.isInitialized());
    const platform::WindowDesc& desc = withConfig.headless.lastWindowDesc();
    CHECK(desc.mode == platform::WindowMode::ExclusiveFullscreen);
    CHECK(desc.modeOptions.monitor == 1U);
    CHECK(desc.modeOptions.videoMode == platform::VideoMode{.size = {1280U, 720U}, .refreshRate = 60U});
}

TEST_CASE("App: a window starts windowed by default", "[engine][app]") {
    const HeadlessApp fixture{headlessConfig()};

    REQUIRE(fixture.app.isInitialized());
    CHECK(fixture.headless.lastWindowDesc().mode == platform::WindowMode::Windowed);
}

TEST_CASE("App: the engine's own UI theme is loaded at start and left for the game to choose",
          "[engine][app][ui]") {
    HeadlessApp fixture{headlessConfig()};
    REQUIRE(fixture.app.isInitialized());
    REQUIRE(fixture.app.defaultUiTheme().isReady());
    CHECK_FALSE(fixture.app.defaultUiTheme().isFallback());
    CHECK(fixture.app.uiTheme().isNull()); // nothing is styled until the game picks a theme
    CHECK(fixture.app.assets().load<scene::UiTheme>(scene::kDefaultUiThemePath).id() ==
          fixture.app.defaultUiTheme().id());
}

TEST_CASE("App: a scene gets the App's UI theme each frame, but a scene that keeps its own",
          "[engine][app][ui]") {
    AppConfig config = headlessConfig();
    config.maxFrames = 3;
    const auto themeAfterRun = [&config](bool keep) {
        HeadlessApp fixture{config};
        REQUIRE(fixture.app.isInitialized());
        fixture.app.uiTheme() = fixture.app.defaultUiTheme();
        scene::Scene& level = fixture.app.scenes().create("Level");
        const assets::Asset<scene::UiTheme> own = fixture.app.assets().load<scene::UiTheme>(
            "game://themes/tool.tuitheme", [] { return scene::UiTheme::parse(R"({"version": 1})"); });
        level.world().resource<scene::UiThemeSettings>() = {.theme = own, .keep = keep};
        CHECK(fixture.app.run(level) == 0);
        const assets::AssetId shown = level.world().resource<scene::UiThemeSettings>().theme.id();
        return shown == own.id()                            ? std::string("own")
               : shown == fixture.app.defaultUiTheme().id() ? "app"
                                                            : "";
    };
    CHECK(themeAfterRun(false) == "app");
    CHECK(themeAfterRun(true) == "own"); // a tool's window, such as the editor's
}

TEST_CASE("App: the console has the engine's commands and variables, and a game's own",
          "[engine][app][console]") {
    AppConfig config = headlessConfig();
    config.maxFrames = 100;
    config.seed = 77;
    HeadlessApp fixture{config};
    i32 lives = 3;
    fixture.app.console().addVariable("player.lives", "lives left", lives, 0, 9);

    CHECK(fixture.app.console().execute("seed").output == "77");
    CHECK(fixture.app.console().execute("time.scale").output == "time.scale = 1");
    CHECK(fixture.app.console().execute("player.lives 5").ok);
    CHECK(lives == 5);

    int updates = 0;
    const int exitCode = fixture.app.run({.update = [&](App& app, f32) {
        if (++updates == 3) {
            CHECK(app.console().execute("quit").ok);
        }
    }});

    CHECK(exitCode == 0);
    CHECK(updates == 3); // the console's quit ended the run
}

TEST_CASE("App: --set name=value runs on the console before the first frame", "[engine][app][console]") {
    const std::array argv{"game",  "--set",    "player.lives=7", "--set", "game.title=My Game",
                          "--set", "nothing=1"};
    AppConfig config = headlessConfig();
    config.maxFrames = 1;
    config.args = {static_cast<int>(argv.size()), argv.data()};
    HeadlessApp fixture{config};
    i32 lives = 3;
    std::string title;
    fixture.app.console().addVariable("player.lives", "lives left", lives, 0, 9);
    fixture.app.console().addVariable("game.title", "the title", title);
    const test::LogCapture logs;
    i32 livesInFirstUpdate = 0;

    static_cast<void>(fixture.app.run({.update = [&](App&, f32) { livesInFirstUpdate = lives; }}));

    CHECK(livesInFirstUpdate == 7);
    CHECK(title == "My Game");
    CHECK(std::ranges::any_of(logs.records(), [](const test::CapturedLog& record) {
        return record.level == LogLevel::Warn &&
               record.message.find("unknown command 'nothing'") != std::string::npos;
    }));
}

TEST_CASE("App: the console's jobs.threads sets the worker threads between frames",
          "[engine][app][console]") {
    const std::array argv{"game", "--set", "jobs.threads=1"};
    AppConfig config = headlessConfig();
    config.maxFrames = 3;
    config.workerThreads = 2;
    config.args = {static_cast<int>(argv.size()), argv.data()};
    HeadlessApp fixture{config};
    CHECK(fixture.app.console().execute("jobs.threads").output == "jobs.threads = 2");

    std::vector<u32> workers;
    static_cast<void>(fixture.app.run({.update = [&](App& app, f32) {
        workers.push_back(app.jobs().workerCount());
        if (workers.size() == 2) {
            CHECK(app.console().execute("jobs.threads 0").ok);
        }
    }}));

    // One from the first frame (the flag), none after the command; the variable reads what runs.
    CHECK(workers == std::vector<u32>{1, 1, 0});
    CHECK(fixture.app.console().execute("jobs.threads").output == "jobs.threads = 0");
}

#if TESERRA_WITH_PROFILER
TEST_CASE("App: the console's debug.profiler switches the profiler's recording", "[engine][app][console]") {
    Profiler& profiler = Profiler::instance();
    const bool wasRecording = profiler.isRecording();
    profiler.setRecording(true);
    AppConfig config = headlessConfig();
    config.maxFrames = 3;
    HeadlessApp fixture{config};
    CHECK(fixture.app.console().execute("debug.profiler").output == "debug.profiler = true");

    std::vector<bool> recording;
    static_cast<void>(fixture.app.run({.update = [&](App& app, f32) {
        recording.push_back(profiler.isRecording());
        if (recording.size() == 1) {
            CHECK(app.console().execute("debug.profiler off").ok);
        } else if (recording.size() == 2) {
            profiler.setRecording(true); // as the Profiler window's Record box does
        }
    }}));

    // Off after the command; back on from the window, which the variable then shows.
    CHECK(recording == std::vector<bool>{true, false, true});
    CHECK(fixture.app.console().execute("debug.profiler").output == "debug.profiler = true");
    profiler.setRecording(wasRecording);
}
#endif

TEST_CASE("App: cheats follow AppConfig::cheats", "[engine][app][console]") {
    AppConfig on = headlessConfig();
    on.cheats = true;
    AppConfig off = headlessConfig();
    off.cheats = false;
    HeadlessApp allowed{on};
    HeadlessApp refused{off};
    bool god = false;
    allowed.app.console().addVariable("god", "no damage", god, {.cheat = true});
    refused.app.console().addVariable("god", "no damage", god, {.cheat = true});

    CHECK(allowed.app.console().execute("god on").ok);
    CHECK(god);
    god = false;
    CHECK_FALSE(refused.app.console().execute("god on").ok);
    CHECK_FALSE(god);
}

TEST_CASE("App: a malformed --frames fails initialization and run() returns 1", "[engine][app]") {
    const auto badArguments = GENERATE(std::vector<const char*>{"game", "--frames", "abc"},
                                       std::vector<const char*>{"game", "--frames", "0"},
                                       std::vector<const char*>{"game", "--frames"});
    AppConfig config = headlessConfig();
    config.args = {static_cast<int>(badArguments.size()), badArguments.data()};
    const test::LogCapture logs;
    HeadlessApp fixture{config};
    bool updated = false;

    CHECK_FALSE(fixture.app.isInitialized());
    REQUIRE(fixture.app.initError() != nullptr);
    CHECK(fixture.app.initError()->code == ErrorCode::InvalidArgument);
    CHECK(fixture.app.run({.update = [&](App&, f32) { updated = true; }}) == 1);
    CHECK_FALSE(updated);
    CHECK(fixture.headless.polls() == 0);
    CHECK(std::ranges::any_of(logs.records(), [](const test::CapturedLog& record) {
        return record.level == LogLevel::Error &&
               record.message.starts_with("Cannot start 'Headless test': ");
    }));
}

TEST_CASE("App: owns a job system with AppConfig::workerThreads workers", "[engine][app][jobs]") {
    AppConfig config = headlessConfig();
    config.workerThreads = 2;
    HeadlessApp fixture{config};
    REQUIRE(fixture.app.isInitialized());
    CHECK(fixture.app.jobs().workerCount() == 2);

    std::vector<u32> squares(1000);
    fixture.app.jobs().parallelFor(0, squares.size(), 64, [&](usize first, usize last) {
        for (usize i = first; i < last; ++i) {
            squares[i] = static_cast<u32>(i * i);
        }
    });
    CHECK(squares[999] == 998'001U);
}

TEST_CASE("App: --workers N sets the worker count, 0 included", "[engine][app][jobs]") {
    const char* const count = GENERATE("0", "3");
    const std::array argv{"game", "--workers", count};
    AppConfig config = headlessConfig();
    config.args = {static_cast<int>(argv.size()), argv.data()};
    HeadlessApp fixture{config};

    REQUIRE(fixture.app.isInitialized());
    CHECK(fixture.app.jobs().workerCount() == (std::string_view{count} == "0" ? 0U : 3U));
}

TEST_CASE("App: a malformed --workers fails initialization", "[engine][app][jobs]") {
    const auto badArguments = GENERATE(std::vector<const char*>{"game", "--workers", "-1"},
                                       std::vector<const char*>{"game", "--workers", "many"},
                                       std::vector<const char*>{"game", "--workers"});
    AppConfig config = headlessConfig();
    config.args = {static_cast<int>(badArguments.size()), badArguments.data()};
    const test::LogCapture logs;
    HeadlessApp fixture{config};

    CHECK_FALSE(fixture.app.isInitialized());
    REQUIRE(fixture.app.initError() != nullptr);
    CHECK(fixture.app.initError()->code == ErrorCode::InvalidArgument);
}

#if TESERRA_ENABLE_ASSERTS
TEST_CASE("App: services assert when initialization failed", "[engine][app]") {
    const std::array argv{"game", "--frames", "x"};
    AppConfig config = headlessConfig();
    config.args = {static_cast<int>(argv.size()), argv.data()};
    HeadlessApp fixture{config};

    REQUIRE_ASSERTS(static_cast<void>(fixture.app.window()));
    REQUIRE_ASSERTS(static_cast<void>(fixture.app.platform()));
    REQUIRE_ASSERTS(static_cast<void>(fixture.app.mounts()));
    REQUIRE_ASSERTS(static_cast<void>(fixture.app.jobs()));
    REQUIRE_ASSERTS(static_cast<void>(fixture.app.device()));
    REQUIRE_ASSERTS(static_cast<void>(fixture.app.renderer()));
}

TEST_CASE("App: without a backend there is no device and no renderer", "[engine][app]") {
    HeadlessApp fixture;

    REQUIRE(fixture.app.isInitialized());
    REQUIRE_ASSERTS(static_cast<void>(fixture.app.device()));
    REQUIRE_ASSERTS(static_cast<void>(fixture.app.renderer()));
    CHECK(fixture.app.backbuffer().isNull());
}
#endif

TEST_CASE("App: a backend the build does not include fails initialization", "[engine][app]") {
    AppConfig config = headlessConfig();
    config.backend = rhi::Backend::Vulkan;
    HeadlessApp fixture{config};

    REQUIRE_FALSE(fixture.app.isInitialized());
    CHECK(fixture.app.initError()->code == ErrorCode::Unsupported);
    CHECK(fixture.app.initError()->message == "The Vulkan backend is not part of this build");
    CHECK(fixture.headless.lastWindowDesc().graphicsApi == platform::GraphicsApi::None);
}

#if TESERRA_HAS_RHI_OPENGL
TEST_CASE("App: the OpenGL backend asks for an OpenGL window", "[engine][app]") {
    AppConfig config = headlessConfig();
    config.backend = rhi::Backend::OpenGL;
    HeadlessApp fixture{config};

    // The headless platform's windows have no context, so the device cannot be created on them.
    CHECK(fixture.headless.lastWindowDesc().graphicsApi == platform::GraphicsApi::OpenGL);
    REQUIRE_FALSE(fixture.app.isInitialized());
    CHECK(fixture.app.initError()->code == ErrorCode::Unsupported);
    CHECK(fixture.app.initError()->message ==
          "The OpenGL backend needs a window created with GraphicsApi::OpenGL");
}
#endif

TEST_CASE("App: a null platform fails initialization", "[engine][app]") {
    App app{headlessConfig(), nullptr};

    CHECK_FALSE(app.isInitialized());
    CHECK(app.initError()->code == ErrorCode::InvalidArgument);
    CHECK(app.run() == 1);
}

TEST_CASE("App: a close request ends the loop after that frame", "[engine][app]") {
    HeadlessApp fixture;
    fixture.headless.queueEvent(2, platform::WindowCloseRequested{});
    int updates = 0;

    const int exitCode = fixture.app.run({.update = [&](App&, f32) { ++updates; }});

    CHECK(exitCode == 0);
    CHECK(updates == 2); // the frame that saw the request still runs
    CHECK(fixture.app.frameCount() == 2);
}

TEST_CASE("App: onCloseRequest can keep the App running", "[engine][app]") {
    HeadlessApp fixture;
    fixture.headless.queueEvent(1, platform::WindowCloseRequested{});
    int asked = 0;

    // The first request is turned down, as an editor does to ask about unsaved work, which quits later.
    const int exitCode = fixture.app.run({.update =
                                              [](App& app, f32) {
                                                  if (app.frameCount() == 3) {
                                                      app.quit(4);
                                                  }
                                              },
                                          .onCloseRequest =
                                              [&](App&) {
                                                  ++asked;
                                                  return false;
                                              }});

    CHECK(asked == 1);
    CHECK(exitCode == 4);
    CHECK(fixture.app.frameCount() == 4);
}

TEST_CASE("App: quit(exitCode) ends the loop and sets the exit code", "[engine][app]") {
    HeadlessApp fixture;

    const int exitCode = fixture.app.run({.update = [](App& app, f32) {
        if (app.frameCount() == 2) { // third frame
            app.quit(3);
        }
    }});

    CHECK(exitCode == 3);
    CHECK(fixture.app.frameCount() == 3);
}

TEST_CASE("App: a close request does not override the game's exit code", "[engine][app]") {
    HeadlessApp fixture;
    fixture.headless.queueEvent(
        1, platform::KeyChanged{.key = platform::Key::Escape, .down = true, .repeat = false});
    fixture.headless.queueEvent(1, platform::WindowCloseRequested{});

    const int exitCode = fixture.app.run({.onEvent = [](App& app, const platform::Event& event) {
        const auto* key = std::get_if<platform::KeyChanged>(&event);
        if (key != nullptr && key->key == platform::Key::Escape) {
            app.quit(7);
        }
    }});

    CHECK(exitCode == 7);
}

TEST_CASE("App: onEvent sees events after Input processed them", "[engine][app]") {
    AppConfig config = headlessConfig();
    config.maxFrames = 2;
    HeadlessApp fixture{config};
    fixture.headless.queueEvent(1,
                                platform::KeyChanged{.key = platform::Key::W, .down = true, .repeat = false});
    bool downInOnEvent = false;
    std::vector<bool> pressedInUpdate;

    static_cast<void>(fixture.app.run({
        .onEvent = [&](App& app,
                       const platform::Event&) { downInOnEvent = app.input().isDown(platform::Key::W); },
        .update = [&](App& app, f32) { pressedInUpdate.push_back(app.input().wasPressed(platform::Key::W)); },
    }));

    CHECK(downInOnEvent);
    CHECK(pressedInUpdate == std::vector<bool>{true, false}); // edges last one frame
}

TEST_CASE("App: actions() are updated after the events, before the callbacks", "[engine][app]") {
    AppConfig config = headlessConfig();
    config.maxFrames = 3;
    HeadlessApp fixture{config};
    fixture.app.actions().addButton("jump", {platform::Key::Space});
    fixture.app.actions().addAxis2D("move", {platform::Axis2DKeys{platform::Key::A, platform::Key::D,
                                                                  platform::Key::S, platform::Key::W}});
    fixture.headless.queueEvent(
        1, platform::KeyChanged{.key = platform::Key::Space, .down = true, .repeat = false});
    fixture.headless.queueEvent(1,
                                platform::KeyChanged{.key = platform::Key::D, .down = true, .repeat = false});
    std::vector<bool> pressed;
    std::vector<Vec2> moves;

    static_cast<void>(fixture.app.run({.update = [&](App& app, f32) {
        pressed.push_back(app.actions().wasPressed("jump"));
        moves.push_back(app.actions().vector("move"));
    }}));

    CHECK(pressed == std::vector<bool>{true, false, false});
    CHECK(moves == std::vector<Vec2>{Vec2{1.0F, 0.0F}, Vec2{1.0F, 0.0F}, Vec2{1.0F, 0.0F}});
}

TEST_CASE("App: a live resize finishes the frame whose poll is underway and begins the next",
          "[engine][app]") {
    AppConfig config = headlessConfig();
    config.maxFrames = 4;
    HeadlessApp fixture{config};
    const auto press = [](platform::Key key) {
        return platform::KeyChanged{.key = key, .down = true, .repeat = false};
    };
    // Poll 2: A, a live resize, B, a second live resize, C.
    fixture.headless.queueEvent(2, press(platform::Key::A));
    fixture.headless.queueLiveResize(2, {640, 360}, {press(platform::Key::B)});
    fixture.headless.queueLiveResize(2, {320, 180}, {press(platform::Key::C)});
    struct Frame {
        u64 poll;
        bool a, b, c;
        std::vector<UVec2> resizes;
    };
    std::vector<Frame> frames;
    std::vector<UVec2> resizes;

    static_cast<void>(fixture.app.run({
        .onEvent =
            [&](App&, const platform::Event& event) {
                if (const auto* resized = std::get_if<platform::WindowResized>(&event)) {
                    resizes.push_back(resized->framebufferSize);
                }
            },
        .update =
            [&](App& app, f32) {
                const platform::Input& input = app.input();
                frames.push_back({fixture.headless.polls(), input.wasPressed(platform::Key::A),
                                  input.wasPressed(platform::Key::B), input.wasPressed(platform::Key::C),
                                  std::exchange(resizes, {})});
            },
    }));

    // Poll 2 runs three frames: up to each resize, and after the last one.
    REQUIRE(frames.size() == 4);
    CHECK(fixture.headless.polls() == 2);
    CHECK(fixture.app.frameCount() == 4);
    CHECK((frames[0].poll == 1 && !frames[0].a && frames[0].resizes.empty()));
    CHECK((frames[1].poll == 2 && frames[1].a && !frames[1].b && !frames[1].c));
    CHECK(frames[1].resizes == std::vector<UVec2>{{640, 360}});
    CHECK((frames[2].poll == 2 && !frames[2].a && frames[2].b && !frames[2].c));
    CHECK(frames[2].resizes == std::vector<UVec2>{{320, 180}});
    CHECK((frames[3].poll == 2 && !frames[3].a && !frames[3].b && frames[3].c));
    CHECK(frames[3].resizes.empty());
}

TEST_CASE("App: a frame that quits during a live resize is the last one", "[engine][app]") {
    AppConfig config = headlessConfig();
    config.maxFrames = 2;
    HeadlessApp fixture{config};
    fixture.headless.queueLiveResize(2, {640, 360});
    fixture.headless.queueLiveResize(2, {320, 180});
    int updates = 0;

    static_cast<void>(fixture.app.run({.update = [&](App&, f32) { ++updates; }}));

    CHECK(updates == 2); // the second frame ends at the first resize; nothing runs after it
    CHECK(fixture.app.frameCount() == 2);
}

TEST_CASE("App: the live-resize handler is set only while run() runs", "[engine][app]") {
    AppConfig config = headlessConfig();
    config.maxFrames = 1;
    HeadlessApp fixture{config};
    bool setWhileRunning = false;

    CHECK_FALSE(fixture.headless.hasLiveResizeHandler());
    static_cast<void>(fixture.app.run(
        {.update = [&](App&, f32) { setWhileRunning = fixture.headless.hasLiveResizeHandler(); }}));

    CHECK(setWhileRunning);
    CHECK_FALSE(fixture.headless.hasLiveResizeHandler());
}

TEST_CASE("App: services are destroyed in reverse order of creation", "[engine][app]") {
    test::Journal journal;
    {
        const HeadlessApp fixture{headlessConfig(), &journal};
        REQUIRE(fixture.app.isInitialized());
        CHECK(journal.empty());
    }

    CHECK(journal == test::Journal{"window destroyed", "platform destroyed"});
}

TEST_CASE("App: several Apps can exist side by side", "[engine][app]") {
    AppConfig first = headlessConfig();
    first.maxFrames = 2;
    AppConfig second = headlessConfig();
    second.maxFrames = 5;
    HeadlessApp a{first};
    HeadlessApp b{second};

    CHECK(a.app.run() == 0);
    CHECK(b.app.run() == 0);

    CHECK(a.app.frameCount() == 2);
    CHECK(b.app.frameCount() == 5);
    CHECK(&a.app.window() != &b.app.window());
}

TEST_CASE("App: leaves a log configured before it alone and writes no log file", "[engine][app]") {
    // The test runner configures the log before any test (test_support.cpp), as a game may before its App.
    REQUIRE(log::isConfigured());
    platform::NativeFileSystem fileSystem;
    const Result<std::string> executableDirectory = fileSystem.executableDirectory();
    REQUIRE(executableDirectory);
    const std::string logFile = "teserra_app_log_test.log";
    const std::string path = *executableDirectory + '/' + logFile;
    std::filesystem::remove(std::filesystem::path{
        std::u8string_view{reinterpret_cast<const char8_t*>(path.data()), path.size()}});

    AppConfig config = headlessConfig();
    config.logFile = logFile;
    HeadlessApp headless{config};
    REQUIRE(headless.app.isInitialized());

    CHECK_FALSE(fileSystem.exists(path));
}
