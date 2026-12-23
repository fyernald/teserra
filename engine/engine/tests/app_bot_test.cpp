// Playtest bots (#605): a bot adds input events from the game's state each frame; they reach the input, the
// actions and the scenes as a player's do, a bot can play for minutes of game time in a test, its run records
// like a player's, and a replay plays without it.

#include <teserra/engine/app.hpp>
#include <teserra/platform/replay.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/test/memory_file_system.hpp>

#include "headless_platform.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <variant>
#include <vector>

using namespace teserra;
using namespace teserra::engine;
using namespace std::chrono_literals;

namespace {

AppConfig botConfig(u64 frames) {
    return {.title = "Bot test", .backend = std::nullopt, .fixedStep = 10ms, .maxFrames = frames};
}

platform::KeyChanged key(platform::Key which, bool down) {
    return {.key = which, .down = down, .repeat = false};
}

// A walker that moves 4 units a second along x while "right" is held and back while "left" is.
struct Walk {
    ecs::Entity walker;
    f32 lowest = 0.0F;
    f32 highest = 0.0F;
};

// A bot that walks right until x reaches 5, then left until x reaches 1, and so on.
struct PacingBot {
    scene::Scene* level = nullptr;
    ecs::Entity walker;
    bool goingRight = true;
    bool holding = false;

    void operator()(App& /*app*/, std::vector<platform::Event>& input) {
        const f32 x = level->world().get<scene::Transform>(walker).position.x;
        const bool turn = goingRight ? x >= 5.0F : x <= 1.0F;
        if (turn || !holding) {
            if (holding) {
                input.emplace_back(key(goingRight ? platform::Key::D : platform::Key::A, false));
            }
            goingRight = turn ? !goingRight : goingRight;
            input.emplace_back(key(goingRight ? platform::Key::D : platform::Key::A, true));
            holding = true;
        }
    }
};

// Runs the walk with `bot` (or none) and returns where the walker went.
Walk runWalk(App& app, std::function<void(App&, std::vector<platform::Event>&)> bot,
             PacingBot* pacing = nullptr) {
    scene::Scene& level = app.scenes().create("walk");
    Walk walk{.walker = level.spawn()};
    level.add<scene::Transform>(walk.walker);
    const platform::ActionId right = app.actions().addButton("right", {platform::Key::D});
    const platform::ActionId left = app.actions().addButton("left", {platform::Key::A});
    if (pacing != nullptr) {
        pacing->level = &level;
        pacing->walker = walk.walker;
    }
    static_cast<void>(app.run(level, {.bot = std::move(bot), .update = [&](App& running, f32 dt) {
                                          f32& x =
                                              level.world().get<scene::Transform>(walk.walker).position.x;
                                          if (running.actions().isDown(right)) {
                                              x += 4.0F * dt;
                                          }
                                          if (running.actions().isDown(left)) {
                                              x -= 4.0F * dt;
                                          }
                                          walk.lowest = std::min(walk.lowest, x);
                                          walk.highest = std::max(walk.highest, x);
                                      }}));
    return walk;
}

} // namespace

TEST_CASE("App: a bot's input reaches the input and the actions as a player's does", "[engine][app][bot]") {
    auto platform = std::make_unique<test::HeadlessPlatform>();
    platform->setFrameTimes({16ms});
    App app(botConfig(5), std::move(platform));
    REQUIRE(app.isInitialized());
    std::vector<bool> down;
    std::vector<bool> pressed;
    u32 frame = 0;
    const platform::ActionId jump = app.actions().addButton("jump", {platform::Key::Space});

    const int code = app.run({.bot =
                                  [&](App& /*running*/, std::vector<platform::Event>& input) {
                                      if (frame == 1) {
                                          input.emplace_back(key(platform::Key::Space, true));
                                      }
                                      if (frame == 3) {
                                          input.emplace_back(key(platform::Key::Space, false));
                                      }
                                  },
                              .update =
                                  [&](App& running, f32 /*dt*/) {
                                      down.push_back(running.input().isDown(platform::Key::Space));
                                      pressed.push_back(running.actions().wasPressed(jump));
                                      ++frame;
                                  }});

    CHECK(code == 0);
    CHECK(down == std::vector<bool>{false, true, true, false, false});
    CHECK(pressed == std::vector<bool>{false, true, false, false, false});
}

TEST_CASE("App: a bot plays a minute of game time, and its run records like a player's",
          "[engine][app][bot]") {
    auto platform = std::make_unique<test::HeadlessPlatform>();
    test::HeadlessPlatform& headless = *platform;
    test::MemoryFileSystem& files = headless.useFileSystem(std::make_unique<test::MemoryFileSystem>());
    headless.setFrameTimes({16ms});
    AppConfig config = botConfig(3750); // 60 seconds of 16 ms frames
    config.recordReplay = "bot.trpl";
    App app(config, std::move(platform));
    REQUIRE(app.isInitialized());
    PacingBot pacing;

    const Walk walk = runWalk(app, std::ref(pacing), &pacing);

    // The bot kept the walker pacing between 1 and 5, a frame's step past either end at most.
    CHECK(app.frameCount() == 3750);
    CHECK(walk.lowest >= 0.0F);
    CHECK(walk.highest >= 5.0F);
    CHECK(walk.highest <= 5.1F);
    const Result<platform::Replay> replay =
        platform::parseReplay(files.readFile("bot.trpl").value_or(std::vector<std::byte>{}));
    REQUIRE(replay.has_value());
    CHECK(replay->frames.size() == 3750);
    const auto keys = std::ranges::count_if(replay->frames, [](const platform::ReplayFrame& frame) {
        return std::ranges::any_of(frame.events, [](const platform::Event& event) {
            return std::holds_alternative<platform::KeyChanged>(event);
        });
    });
    CHECK(keys > 10); // it turned many times
}

TEST_CASE("App: a replay plays without the bot, and repeats the bot's run", "[engine][app][bot]") {
    auto recordPlatform = std::make_unique<test::HeadlessPlatform>();
    test::HeadlessPlatform& recording = *recordPlatform;
    test::MemoryFileSystem& files = recording.useFileSystem(std::make_unique<test::MemoryFileSystem>());
    recording.setFrameTimes({16ms});
    AppConfig recordConfig = botConfig(300);
    recordConfig.recordReplay = "bot.trpl";
    Walk recorded;
    std::vector<std::byte> file;
    {
        App app(recordConfig, std::move(recordPlatform));
        REQUIRE(app.isInitialized());
        PacingBot pacing;
        recorded = runWalk(app, std::ref(pacing), &pacing);
        file = files.readFile("bot.trpl").value_or(std::vector<std::byte>{});
    }
    REQUIRE_FALSE(file.empty());

    auto playPlatform = std::make_unique<test::HeadlessPlatform>();
    static_cast<void>(
        playPlatform->useFileSystem(std::make_unique<test::MemoryFileSystem>()).writeFile("bot.trpl", file));
    AppConfig playConfig = botConfig(0);
    playConfig.playReplay = "bot.trpl";
    App app(playConfig, std::move(playPlatform));
    REQUIRE(app.isInitialized());
    u32 botCalls = 0;

    const Walk replayed =
        runWalk(app, [&](App& /*running*/, std::vector<platform::Event>& /*input*/) { ++botCalls; });

    CHECK(botCalls == 0);
    CHECK(replayed.lowest == recorded.lowest);
    CHECK(replayed.highest == recorded.highest);
}
