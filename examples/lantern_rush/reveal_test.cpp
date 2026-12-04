// An EPIC card's arrival (#491).

#include "reveal.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace lantern;

TEST_CASE("Lantern Rush: an arrival rises in a blink and fades to nothing", "[lantern_rush][reveal]") {
    CHECK(arrivalPulse(-1.0F) == 0.0F);
    CHECK(arrivalPulse(0.0F) == 0.0F);
    CHECK(arrivalPulse(balance::kArrivalRise) == 1.0F);
    float last = 1.0F;
    const int falls = static_cast<int>((balance::kArrivalSeconds - balance::kArrivalRise) / 0.05F);
    for (int step = 1; step < falls; ++step) {
        const float since = balance::kArrivalRise + (static_cast<float>(step) * 0.05F);
        CHECK(arrivalPulse(since) <= last);
        last = arrivalPulse(since);
    }
    CHECK(arrivalPulse(balance::kArrivalSeconds) == 0.0F);
    CHECK(arrivalPulse(100.0F) == 0.0F);
}

TEST_CASE("Lantern Rush: the cards shake within bounds and then rest in their places",
          "[lantern_rush][reveal]") {
    bool moved = false;
    for (int step = 0; step < static_cast<int>(balance::kQuakeSeconds / 0.01F); ++step) {
        const float since = static_cast<float>(step) * 0.01F;
        const teserra::Vec2 off = cardQuake(since);
        CHECK(std::abs(off.x) <= balance::kQuakeReach);
        CHECK(std::abs(off.y) <= balance::kQuakeReach);
        moved = moved || std::abs(off.x) > 5.0F;
    }
    CHECK(moved);
    CHECK(cardQuake(balance::kQuakeSeconds) == teserra::Vec2{0.0F});
    CHECK(cardQuake(-1.0F) == teserra::Vec2{0.0F});
}
