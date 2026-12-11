// The spitter's rules (#441): when it joins, where it stands, how often it spits and when a blob hits.

#include "spit.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>

using namespace lantern;

TEST_CASE("Lantern Rush: spitters join the crowd late, and a demo meets them early", "[lantern_rush][spit]") {
    CHECK_FALSE(spitterJoins(2.9F, balance::kSpittersFromHeat, 0.0F));
    CHECK(spitterJoins(3.0F, balance::kSpittersFromHeat, 0.0F));
    CHECK(spitterJoins(9.0F, balance::kSpittersFromHeat, balance::kSpitterShare - 0.01F));
    CHECK_FALSE(spitterJoins(9.0F, balance::kSpittersFromHeat, balance::kSpitterShare));
    CHECK(balance::kDemoSpittersFromHeat < balance::kSpittersFromHeat);
}

TEST_CASE("Lantern Rush: a share of a stress run's goblins are spitters", "[lantern_rush][spit]") {
    std::size_t spitters = 0;
    for (teserra::u32 index = 0; index < 1000; ++index) {
        spitters += stressSpitter(index) ? 1U : 0U;
    }
    CHECK(spitters == 250);
    CHECK(stressSpitter(0));
    CHECK_FALSE(stressSpitter(1));
}

TEST_CASE("Lantern Rush: a spitter stands within its range and spits a little beyond",
          "[lantern_rush][spit]") {
    CHECK_FALSE(spitterStands(balance::kSpitRange + 0.1F));
    CHECK(spitterStands(balance::kSpitRange));
    CHECK(spitterMaySpit(balance::kSpitRange * 1.25F));
    CHECK_FALSE(spitterMaySpit(balance::kSpitRange * 1.3F));
    // It can spit before it has stopped, never after it has.
    CHECK(balance::kSpitRange * 1.25F > balance::kSpitRange);
}

TEST_CASE("Lantern Rush: the time between spits varies around the usual", "[lantern_rush][spit]") {
    using Catch::Approx;
    CHECK(spitDelay(0.0F) == Approx(0.6F * balance::kSpitEvery));
    CHECK(spitDelay(1.0F) == Approx(1.4F * balance::kSpitEvery));
    CHECK(spitDelay(0.5F) > spitDelay(0.1F));
    // A roll outside [0, 1] stays inside the range.
    CHECK(spitDelay(-3.0F) == spitDelay(0.0F));
    CHECK(spitDelay(7.0F) == spitDelay(1.0F));
}

TEST_CASE("Lantern Rush: a blob hits only what it passes close to", "[lantern_rush][spit]") {
    CHECK(spitHits(0.0F));
    CHECK(spitHits(balance::kSpitReach));
    CHECK_FALSE(spitHits(balance::kSpitReach + 0.01F));
}

TEST_CASE("Lantern Rush: a blob's reach is more than the walk it makes between frames",
          "[lantern_rush][spit]") {
    // At 30 frames a second a blob moves kSpitSpeed / 30 a frame, which must not jump over the bearer.
    CHECK(balance::kSpitSpeed / 30.0F < balance::kSpitReach * 2.0F);
    // It flies far enough to cross the spitter's range.
    CHECK(balance::kSpitSpeed * balance::kSpitSeconds > balance::kSpitRange * 1.25F);
}
