// Gamepad rumble bookkeeping (#621): strengths are clamped, a rumble ends after its time, a new one replaces
// the one that runs, and an empty one stops it.

#include "common/rumble_tracker.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>

using namespace teserra;
using namespace teserra::platform;

TEST_CASE("clampRumble: strengths stay between 0 and 1, and a NaN is 0", "[platform][gamepad][rumble]") {
    const GamepadRumble clamped = clampRumble({.low = 2.0F, .high = -1.0F, .seconds = 0.5F});
    CHECK(clamped.low == 1.0F);
    CHECK(clamped.high == 0.0F);
    CHECK(clamped.seconds == 0.5F);
    const GamepadRumble nan = clampRumble({.low = std::numeric_limits<f32>::quiet_NaN(),
                                           .high = 0.5F,
                                           .seconds = std::numeric_limits<f32>::quiet_NaN()});
    CHECK(nan.low == 0.0F);
    CHECK(nan.seconds == 0.0F);
    CHECK_FALSE(isRumbling(nan));
}

TEST_CASE("isRumbling: needs a strength and a time", "[platform][gamepad][rumble]") {
    CHECK(isRumbling({.low = 0.1F, .high = 0.0F, .seconds = 0.1F}));
    CHECK(isRumbling({.low = 0.0F, .high = 0.1F, .seconds = 0.1F}));
    CHECK_FALSE(isRumbling({.low = 0.0F, .high = 0.0F, .seconds = 1.0F}));
    CHECK_FALSE(isRumbling({.low = 1.0F, .high = 1.0F, .seconds = 0.0F}));
}

TEST_CASE("RumbleTracker: a rumble ends after its seconds, and only that gamepad's",
          "[platform][gamepad][rumble]") {
    RumbleTracker tracker;
    CHECK(tracker.start(0, {.low = 1.0F, .high = 0.5F, .seconds = 0.3F}));
    CHECK(tracker.start(2, {.low = 0.2F, .high = 0.0F, .seconds = 1.0F}));
    CHECK(tracker.active(0));
    CHECK_FALSE(tracker.active(1));
    CHECK(tracker.activeMask() == 0b101U);

    CHECK(tracker.update(0.2F) == 0U);
    CHECK(tracker.current(0).seconds < 0.11F);
    CHECK(tracker.current(0).high == 0.5F);
    CHECK(tracker.update(0.2F) == 0b001U); // gamepad 0 ended
    CHECK_FALSE(tracker.active(0));
    CHECK(tracker.current(0).low == 0.0F);
    CHECK(tracker.active(2));
    CHECK(tracker.update(1.0F) == 0b100U);
    CHECK(tracker.activeMask() == 0U);
    CHECK(tracker.update(1.0F) == 0U); // nothing runs: nothing ends twice
}

TEST_CASE("RumbleTracker: a new rumble replaces the old one, an empty one stops it",
          "[platform][gamepad][rumble]") {
    RumbleTracker tracker;
    static_cast<void>(tracker.start(1, {.low = 1.0F, .high = 1.0F, .seconds = 0.1F}));
    CHECK(tracker.start(1, {.low = 0.3F, .high = 0.0F, .seconds = 2.0F}));
    CHECK(tracker.current(1).low == 0.3F);
    CHECK(tracker.update(0.5F) == 0U); // the new, longer time counts

    CHECK_FALSE(tracker.start(1, {.low = 0.0F, .high = 0.0F, .seconds = 1.0F}));
    CHECK_FALSE(tracker.active(1));
    tracker.stop(1); // nothing to stop is fine
    CHECK(tracker.activeMask() == 0U);
}
