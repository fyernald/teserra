// The tones and the climb of the sounds (#484).

#include "sound.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace lantern;
using Catch::Approx;

TEST_CASE("Lantern Rush: no pitch leaves the limits, however it is varied", "[lantern_rush][sound]") {
    for (const float variation : {0.0F, 0.05F, 0.1F}) {
        for (int step = 4; step < 60; ++step) {
            const float pitch = static_cast<float>(step) * 0.05F; // 0.2 to 2.95
            const float start = safePitch(pitch, variation);
            CHECK(start * (1.0F - variation) >= kLowestPitch - 1.0e-4F);
            CHECK(start * (1.0F + variation) <= kHighestPitch + 1.0e-4F);
        }
    }
    // The tones themselves are all heard as they are with a cue's small variation.
    for (const float tone : kTones) {
        CHECK(safePitch(tone, 0.05F) == Approx(tone));
    }
}

TEST_CASE("Lantern Rush: gathers in a row climb, and start over after a pause", "[lantern_rush][sound]") {
    Climb climb;
    CHECK(climb.next() == 1.0F);
    climb.tick(0.1F);
    CHECK(climb.next() == Approx(1.0F + kClimbStep));
    for (int i = 0; i < 20; ++i) {
        static_cast<void>(climb.next());
    }
    CHECK(climb.next() == Approx(1.0F + (kClimbStep * static_cast<float>(kClimbSteps))));
    climb.tick(kClimbSeconds + 0.1F);
    CHECK(climb.next() == 1.0F);
}
