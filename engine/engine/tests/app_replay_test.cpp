// App replays (#605): a run records its input and the length of its frames, and playing the file back gives
// the same game whatever the machine does meanwhile (other frame times, other keys, a stray close request
// aside). Each frame's state hashes go with it, so a replay that drifts says where.

#include <teserra/core/random.hpp>
#include <teserra/engine/app.hpp>
#include <teserra/platform/replay.hpp>
#include <teserra/scene/state_hash.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/test/log_capture.hpp>
#include <teserra/test/memory_file_system.hpp>

#include "headless_platform.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using namespace teserra;
using namespace teserra::engine;
using namespace std::chrono_literals;

namespace {

AppConfig replayConfig(u64 frames) {
    return {.title = "Replay test", .backend = std::nullopt, .fixedStep = 10ms, .maxFrames = frames};
}

// What a run saw: for each frame, the length the callbacks were given and the state of two keys.
struct Seen {
    std::vector<f32> deltas;
    std::vector<bool> spaceDown;
    std::vector<bool> spacePressed;
    std::vector<u32> randoms;

    bool operator==(const Seen&) const = default;
};

Seen runAndSee(App& app) {
    Seen seen;
    scene::Scene& level = app.scenes().create("level");
    static_cast<void>(app.run(level, {.update = [&](App& running, f32 dt) {
                                  seen.deltas.push_back(dt);
                                  seen.spaceDown.push_back(running.input().isDown(platform::Key::Space));
                                  seen.spacePressed.push_back(
                                      running.input().wasPressed(platform::Key::Space));
                                  seen.randoms.push_back(level.world().resource<Random>().nextU32());
                              }}));
    return seen;
}

platform::KeyChanged key(platform::Key which, bool down) {
    return {.key = which, .down = down, .repeat = false};
}

// Runs a scene with one walker that moves `speed(frame)` units a second along x and draws a random number
// each frame.
void runWalker(App& app, const std::function<f32(u32)>& speed) {
    scene::Scene& level = app.scenes().create("walk");
    const ecs::Entity walker = level.spawn();
    level.add<scene::Transform>(walker);
    u32 frame = 0;
    static_cast<void>(app.run(level, {.update = [&](App& /*running*/, f32 dt) {
                                  level.world().get<scene::Transform>(walker).position.x += speed(frame) * dt;
                                  static_cast<void>(level.world().resource<Random>().nextU32());
                                  ++frame;
                              }}));
}

// Records a walk of `frames` frames at a constant speed and returns the replay file.
std::vector<std::byte> recordWalk(u64 frames) {
    auto platform = std::make_unique<test::HeadlessPlatform>();
    test::HeadlessPlatform& headless = *platform;
    test::MemoryFileSystem& files = headless.useFileSystem(std::make_unique<test::MemoryFileSystem>());
    headless.setFrameTimes({16ms, 20ms, 16ms});
    AppConfig config = replayConfig(frames);
    config.recordReplay = "walk.trpl";
    App app(config, std::move(platform));
    REQUIRE(app.isInitialized());
    runWalker(app, [](u32) { return 2.0F; });
    return files.readFile("walk.trpl").value_or(std::vector<std::byte>{});
}

// Whether a message of `log` holds `text`.
bool logged(const test::LogCapture& log, std::string_view text) {
    return std::ranges::any_of(log.records(), [&](const test::CapturedLog& record) {
        return record.message.find(text) != std::string::npos;
    });
}

// An App that plays `file`.
std::unique_ptr<App> replayApp(const std::vector<std::byte>& file) {
    auto platform = std::make_unique<test::HeadlessPlatform>();
    static_cast<void>(
        platform->useFileSystem(std::make_unique<test::MemoryFileSystem>()).writeFile("walk.trpl", file));
    AppConfig config = replayConfig(0);
    config.playReplay = "walk.trpl";
    auto app = std::make_unique<App>(config, std::move(platform));
    REQUIRE(app->isInitialized());
    return app;
}

} // namespace

TEST_CASE("App: a recorded run plays back the same", "[engine][app][replay]") {
    // Record: scripted frame times and input.
    auto recordPlatform = std::make_unique<test::HeadlessPlatform>();
    test::HeadlessPlatform& recording = *recordPlatform;
    test::MemoryFileSystem& recordFiles = recording.useFileSystem(std::make_unique<test::MemoryFileSystem>());
    recording.setFrameTimes({16ms, 20ms, 7ms, 33ms, 16ms});
    recording.queueEvent(2, key(platform::Key::Space, true));
    recording.queueEvent(4, key(platform::Key::Space, false));
    AppConfig recordConfig = replayConfig(5);
    recordConfig.seed = 99;
    recordConfig.recordReplay = "run.trpl";
    Seen recorded;
    Result<std::vector<std::byte>> file; // read while the App, which owns the file system, is alive
    {
        App app(recordConfig, std::move(recordPlatform));
        REQUIRE(app.isInitialized());
        recorded = runAndSee(app);
        file = recordFiles.readFile("run.trpl");
    }
    REQUIRE(file.has_value());
    REQUIRE(recorded.deltas.size() == 5);
    CHECK(recorded.spaceDown == std::vector<bool>{false, true, true, false, false});

    // Play it on a machine that behaves differently: other frame times, other keys, another seed in the
    // config.
    auto playPlatform = std::make_unique<test::HeadlessPlatform>();
    test::HeadlessPlatform& playing = *playPlatform;
    test::MemoryFileSystem& playFiles = playing.useFileSystem(std::make_unique<test::MemoryFileSystem>());
    REQUIRE(playFiles.writeFile("run.trpl", *file).has_value());
    playing.setFrameTimes({1ms, 1ms, 1ms});
    playing.queueEvent(1, key(platform::Key::Space, true)); // pressed for real: the replay ignores it
    playing.queueEvent(3, key(platform::Key::Space, false));
    AppConfig playConfig = replayConfig(0);
    playConfig.seed = 5;
    playConfig.playReplay = "run.trpl";
    Seen replayed;
    {
        App app(playConfig, std::move(playPlatform));
        REQUIRE(app.isInitialized());
        CHECK(app.seed() == 99);
        replayed = runAndSee(app);
    }

    CHECK(replayed == recorded);
}

TEST_CASE("App: a replay ends the run after its last frame", "[engine][app][replay]") {
    auto recordPlatform = std::make_unique<test::HeadlessPlatform>();
    test::HeadlessPlatform& recording = *recordPlatform;
    test::MemoryFileSystem& recordFiles = recording.useFileSystem(std::make_unique<test::MemoryFileSystem>());
    recording.setFrameTimes({10ms});
    AppConfig recordConfig = replayConfig(3);
    recordConfig.recordReplay = "short.trpl";
    std::vector<std::byte> file;
    {
        App app(recordConfig, std::move(recordPlatform));
        static_cast<void>(runAndSee(app));
        file = recordFiles.readFile("short.trpl").value_or(std::vector<std::byte>{});
    }
    REQUIRE_FALSE(file.empty());

    auto playPlatform = std::make_unique<test::HeadlessPlatform>();
    test::HeadlessPlatform& playing = *playPlatform;
    static_cast<void>(
        playing.useFileSystem(std::make_unique<test::MemoryFileSystem>()).writeFile("short.trpl", file));
    AppConfig playConfig = replayConfig(0); // no frame limit: only the replay ends the run
    playConfig.playReplay = "short.trpl";
    App app(playConfig, std::move(playPlatform));
    REQUIRE(app.isInitialized());

    const Seen seen = runAndSee(app);

    // The three recorded frames, and not one more.
    CHECK(seen.deltas.size() == 3);
    CHECK(app.frameCount() == 3);
}

TEST_CASE("App: a file that is not a replay stops the start, and --record and --replay are flags",
          "[engine][app][replay]") {
    const test::LogCapture logs;
    auto platform = std::make_unique<test::HeadlessPlatform>();
    static_cast<void>(platform->useFileSystem(std::make_unique<test::MemoryFileSystem>())
                          .writeFile("bad.trpl", std::as_bytes(std::span(std::string_view("not a replay")))));
    AppConfig config = replayConfig(1);
    config.playReplay = "bad.trpl";

    const App bad(config, std::move(platform));
    CHECK_FALSE(bad.isInitialized());

    const std::array argv{"game", "--record", "a.trpl", "--replay", "missing.trpl"};
    AppConfig flagged = replayConfig(1);
    flagged.args = {static_cast<int>(argv.size()), argv.data()};
    const App missing(flagged, std::make_unique<test::HeadlessPlatform>());
    CHECK_FALSE(missing.isInitialized()); // --replay named a file that is not there
}

TEST_CASE("App: a replay keeps each frame's state hashes, and a run that repeats does not drift",
          "[engine][app][replay]") {
    const std::vector<std::byte> file = recordWalk(4);
    const Result<platform::Replay> replay = platform::parseReplay(file);
    REQUIRE(replay.has_value());
    CHECK(replay->header.stateNames == std::vector<std::string>{"Transform", "Random"});
    REQUIRE(replay->frames.size() == 4);
    for (const platform::ReplayFrame& frame : replay->frames) {
        CHECK(frame.stateHashes.size() == 2);
    }
    CHECK(replay->frames[0].stateHashes != replay->frames[1].stateHashes); // the walker moved

    const std::unique_ptr<App> app = replayApp(file);
    runWalker(*app, [](u32) { return 2.0F; });

    CHECK(app->frameCount() == 4);
    CHECK_FALSE(app->replayDrift().has_value());
}

TEST_CASE("App: a replay that drifts names the first frame and the state that differs",
          "[engine][app][replay]") {
    const std::vector<std::byte> file = recordWalk(5);
    const test::LogCapture log;

    // The walker goes faster from the third frame on, which the recording did not.
    const std::unique_ptr<App> app = replayApp(file);
    runWalker(*app, [](u32 frame) { return frame < 2 ? 2.0F : 3.0F; });

    const std::optional<ReplayDrift> drift = app->replayDrift();
    REQUIRE(drift.has_value());
    CHECK(drift.value_or(ReplayDrift{}).frame == 2);
    CHECK(drift.value_or(ReplayDrift{}).state == "Transform");
    CHECK(logged(log, "drifts from its recording at frame 2: Transform differs"));
}

TEST_CASE("App: a replay that hashes other state is played without comparing", "[engine][app][replay]") {
    const std::vector<std::byte> file = recordWalk(3);
    const test::LogCapture log;

    const std::unique_ptr<App> app = replayApp(file);
    app->stateHasher().addResource<Random>(
        "Another random", [](scene::StateHash& hash, const Random& random) { hash.add(random.seed()); });
    runWalker(*app, [](u32) { return 9.0F; });

    CHECK_FALSE(app->replayDrift().has_value());
    CHECK(logged(log, "hashes other state"));
}
