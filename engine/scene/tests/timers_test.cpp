// Timers (#639): one-shot and repeating timers on an entity send TimerFinished from the scene's Time, pause
// with the game unless unscaled, and end with their entity; a Cooldown is ready again after its duration.

#include <teserra/scene/timers.hpp>

#include <teserra/ecs/events.hpp>
#include <teserra/scene/scene.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <vector>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;

namespace {

constexpr u32 kFuse = 1;
constexpr u32 kBlink = 2;

// Runs one Update of `seconds` and returns the ids of the timers that finished in it.
std::vector<u32> step(Scene& level, f32 seconds) {
    auto& events = level.world().resource<ecs::Events<TimerFinished>>();
    ecs::EventCursor cursor = events.latest(); // only what this frame sends
    level.time().advance(seconds, 0.02F);
    level.run(ecs::Phase::Update);
    std::vector<u32> ids;
    events.read(cursor, [&](const TimerFinished& finished) { ids.push_back(finished.id); });
    return ids;
}

} // namespace

TEST_CASE("Timers: a one-shot timer finishes once and is gone", "[scene][timers]") {
    Scene level{"timers"};
    const ecs::Entity bomb = level.spawn();
    level.add<Timers>(bomb);
    Timers& timers = level.world().get<Timers>(bomb);

    REQUIRE(timers.start(kFuse, 1.0F));
    CHECK(timers.running(kFuse));
    CHECK(step(level, 0.4F).empty());
    CHECK(timers.remaining(kFuse) == Approx(0.6F));
    CHECK(timers.progress(kFuse) == Approx(0.4F));
    CHECK(step(level, 0.4F).empty());
    CHECK(step(level, 0.4F) == std::vector<u32>{kFuse});

    CHECK_FALSE(timers.running(kFuse));
    CHECK(step(level, 1.0F).empty());
}

TEST_CASE("Timers: a repeating timer sends an event per period and keeps its overrun", "[scene][timers]") {
    Scene level{"timers"};
    const ecs::Entity lamp = level.spawn();
    level.add<Timers>(lamp);
    Timers& timers = level.world().get<Timers>(lamp);
    REQUIRE(timers.start(kBlink, 0.5F, {.repeat = true}));

    CHECK(step(level, 0.6F) == std::vector<u32>{kBlink});
    CHECK(timers.remaining(kBlink) == Approx(0.4F)); // 0.1 into the next period
    // A long frame spans two periods and a bit.
    CHECK(step(level, 1.2F) == std::vector<u32>{kBlink, kBlink});
    CHECK(timers.running(kBlink));
}

TEST_CASE("Timers: game time stops with a pause, real time does not", "[scene][timers]") {
    Scene level{"timers"};
    const ecs::Entity entity = level.spawn();
    level.add<Timers>(entity);
    Timers& timers = level.world().get<Timers>(entity);
    REQUIRE(timers.start(kFuse, 1.0F));
    REQUIRE(timers.start(kBlink, 1.0F, {.unscaled = true}));

    level.time().setTimeScale(0.0F);
    CHECK(step(level, 1.5F) == std::vector<u32>{kBlink}); // only the real-time one
    CHECK(timers.running(kFuse));
    level.time().setTimeScale(1.0F);
    CHECK(step(level, 1.5F) == std::vector<u32>{kFuse});
}

TEST_CASE("Timers: pause, restart, stop and the limit", "[scene][timers]") {
    Scene level{"timers"};
    const ecs::Entity entity = level.spawn();
    level.add<Timers>(entity);
    Timers& timers = level.world().get<Timers>(entity);
    REQUIRE(timers.start(kFuse, 1.0F));

    timers.pause(kFuse);
    CHECK(step(level, 5.0F).empty());
    timers.pause(kFuse, false);
    CHECK(step(level, 0.5F).empty());
    REQUIRE(timers.start(kFuse, 1.0F)); // starts over
    CHECK(timers.remaining(kFuse) == Approx(1.0F));
    CHECK(timers.count() == 1);
    timers.stop(kFuse);
    CHECK(step(level, 5.0F).empty());
    CHECK(timers.count() == 0);

    for (u32 id = 0; id < Timers::kMaxTimers; ++id) {
        REQUIRE(timers.start(id, 1.0F));
    }
    CHECK_FALSE(timers.start(99, 1.0F)); // full
    CHECK(timers.start(3, 2.0F));        // an id that runs can restart
}

TEST_CASE("Timers: a destroyed entity sends nothing, and a zero timer runs out at once", "[scene][timers]") {
    Scene level{"timers"};
    const ecs::Entity doomed = level.spawn();
    level.add<Timers>(doomed);
    REQUIRE(level.world().get<Timers>(doomed).start(kFuse, 1.0F));
    const ecs::Entity instant = level.spawn();
    level.add<Timers>(instant);
    REQUIRE(level.world().get<Timers>(instant).start(kBlink, 0.0F));

    level.world().destroy(doomed);

    CHECK(step(level, 2.0F) == std::vector<u32>{kBlink});
}

TEST_CASE("Cooldown: ready again after its duration", "[scene][timers]") {
    Cooldown cooldown{.duration = 2.0F};

    CHECK(cooldown.ready());
    CHECK(cooldown.trigger());
    CHECK_FALSE(cooldown.ready());
    CHECK_FALSE(cooldown.trigger()); // not again while it counts
    cooldown.update(0.5F);
    CHECK(cooldown.progress() == Approx(0.25F));
    cooldown.update(5.0F);
    CHECK(cooldown.ready());
    CHECK(cooldown.progress() == 1.0F);
    CHECK(cooldown.trigger());
    cooldown.reset();
    CHECK(cooldown.ready());
    CHECK(Cooldown{.duration = 0.0F}.progress() == 1.0F);
}
