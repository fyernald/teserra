// A Goblin Chief's entrance (#511): how the camera glides to it, holds and comes back.

#include "entrance.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace lantern;

TEST_CASE("Lantern Rush: the entrance's camera glides out, holds and glides back",
          "[lantern_rush][entrance]") {
    // On the bearer at the start and at the end, on the chief all through the hold.
    CHECK(entranceAlong(0.0F) == 0.0F);
    CHECK(entranceAlong(balance::kEntranceGlide) == Catch::Approx(1.0F));
    CHECK(entranceAlong(balance::kEntranceGlide + (balance::kEntranceHold * 0.5F)) == 1.0F);
    CHECK(entranceAlong(balance::kEntranceGlide + balance::kEntranceHold) == Catch::Approx(1.0F));
    CHECK(entranceAlong(balance::kEntranceSeconds) == 0.0F);
    // Halfway through a glide it is halfway, and each is eased: slow at its ends.
    CHECK(entranceAlong(balance::kEntranceGlide * 0.5F) == Catch::Approx(0.5F));
    CHECK(entranceAlong(0.05F) < 0.05F / balance::kEntranceGlide);
    // Before and after it, the bearer.
    CHECK(entranceAlong(-1.0F) == 0.0F);
    CHECK(entranceAlong(100.0F) == 0.0F);
}

TEST_CASE("Lantern Rush: the camera never jumps and never leaves the line to the chief",
          "[lantern_rush][entrance]") {
    float last = 0.0F;
    for (int step = 0; step <= 400; ++step) {
        const float seconds = balance::kEntranceSeconds * static_cast<float>(step) / 400.0F;
        const float along = entranceAlong(seconds);
        CHECK(along >= 0.0F);
        CHECK(along <= 1.0F);
        // The time between two steps is under a hundredth of the whole; the camera moves a fraction of it.
        CHECK(std::abs(along - last) < 0.06F);
        last = along;
    }
}

TEST_CASE("Lantern Rush: the entrance lasts a few seconds and is over at its end",
          "[lantern_rush][entrance]") {
    CHECK(balance::kEntranceSeconds == Catch::Approx(3.8F));
    CHECK(balance::kEntranceHold >= 1.5F);
    CHECK_FALSE(entranceDone(0.0F));
    CHECK_FALSE(entranceDone(balance::kEntranceSeconds - 0.01F));
    CHECK(entranceDone(balance::kEntranceSeconds));
    CHECK(entranceDone(100.0F));
}

TEST_CASE("Lantern Rush: the camera looks along the line from the bearer to the chief",
          "[lantern_rush][entrance]") {
    const teserra::Vec2 bearer{10.0F, 20.0F};
    const teserra::Vec2 chief{30.0F, 40.0F};
    const teserra::Vec2 start = entranceCamera(bearer, chief, 0.0F);
    CHECK(start.x == 10.0F);
    CHECK(start.y == 20.0F);
    const teserra::Vec2 held = entranceCamera(bearer, chief, balance::kEntranceGlide + 0.5F);
    CHECK(held.x == Catch::Approx(30.0F));
    CHECK(held.y == Catch::Approx(40.0F));
    const teserra::Vec2 half = entranceCamera(bearer, chief, balance::kEntranceGlide * 0.5F);
    CHECK(half.x == Catch::Approx(20.0F));
    CHECK(half.y == Catch::Approx(30.0F));
    const teserra::Vec2 over = entranceCamera(bearer, chief, balance::kEntranceSeconds);
    CHECK(over.x == 10.0F);
    CHECK(over.y == 20.0F);
}
