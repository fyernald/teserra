// The crowd's curve (balance.hpp): thin at first, growing with the bearer's level.

#include "balance.hpp"

#include <catch2/catch_test_macros.hpp>

namespace balance = lantern::balance;
using teserra::u32;

TEST_CASE("Lantern Rush: the crowd starts thin", "[lantern_rush][balance]") {
    CHECK(balance::spawnsPerSecond(1) < 1.0F);
    CHECK(balance::maxAlive(1) <= 20);
    CHECK(balance::spawnsPerSecond(5) < 2.5F);
    CHECK(balance::maxAlive(5) < 60);
}

TEST_CASE("Lantern Rush: the crowd grows with the level and becomes a horde late",
          "[lantern_rush][balance]") {
    for (u32 level = 1; level < 60; ++level) {
        CHECK(balance::spawnsPerSecond(level + 1) >= balance::spawnsPerSecond(level));
        CHECK(balance::maxAlive(level + 1) >= balance::maxAlive(level));
    }
    CHECK(balance::spawnsPerSecond(30) > 20.0F);
    CHECK(balance::maxAlive(30) > 500);
    CHECK(balance::maxAlive(1000) == 600);
    CHECK(balance::spawnsPerSecond(1000) == 30.0F);
}

TEST_CASE("Lantern Rush: later levels ask for much more gold", "[lantern_rush][balance]") {
    CHECK(balance::xpForNextLevel(1) == 7);
    CHECK(balance::xpForNextLevel(10) == 50);
    CHECK(balance::xpForNextLevel(30) == 244);
}

TEST_CASE("Lantern Rush: time only sets a floor under the crowd's level", "[lantern_rush][balance]") {
    CHECK(balance::crowdLevel(1, 0.0F) == 1);
    CHECK(balance::crowdLevel(1, 39.0F) == 1);
    CHECK(balance::crowdLevel(1, 200.0F) == 6);
    CHECK(balance::crowdLevel(12, 200.0F) == 12);
    CHECK(balance::crowdLevel(1, -1.0F) == 1);
}
