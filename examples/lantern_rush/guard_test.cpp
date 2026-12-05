// The shield goblin (#517): which arrows its shield takes, how long it lasts and when the goblins join.

#include "guard.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace lantern;

TEST_CASE("Lantern Rush: a shield takes the arrows that come at its face", "[lantern_rush][guard]") {
    // The shield faces right, toward a bearer on that side.
    const teserra::Vec2 way{1.0F, 0.0F};
    // An arrow flying left meets it head on.
    CHECK(shieldBlocks(way, {-5.0F, 0.0F}));
    // Slanted a little either way, it still does.
    CHECK(shieldBlocks(way, {-5.0F, 3.0F}));
    CHECK(shieldBlocks(way, {-5.0F, -3.0F}));
    // From the side, from behind and along the shield's way, it does not.
    CHECK_FALSE(shieldBlocks(way, {0.0F, 5.0F}));
    CHECK_FALSE(shieldBlocks(way, {0.0F, -5.0F}));
    CHECK_FALSE(shieldBlocks(way, {5.0F, 0.0F}));
    CHECK_FALSE(shieldBlocks(way, {5.0F, 5.0F}));
    // The length of the vectors does not matter.
    CHECK(shieldBlocks({0.001F, 0.0F}, {-1000.0F, 0.0F}));
}

TEST_CASE("Lantern Rush: the shield's arc is a little over a third of the way round",
          "[lantern_rush][guard]") {
    const teserra::Vec2 way{0.0F, 1.0F};
    // Just inside and just outside the half arc either side of straight on.
    for (const float sign : {-1.0F, 1.0F}) {
        const float inside = balance::kGuardHalfArc - 0.05F;
        const float outside = balance::kGuardHalfArc + 0.05F;
        CHECK(shieldBlocks(way, {sign * std::sin(inside), -std::cos(inside)}));
        CHECK_FALSE(shieldBlocks(way, {sign * std::sin(outside), -std::cos(outside)}));
    }
    // Which side it faces is the bearer's, whichever way that is.
    CHECK(shieldBlocks({-1.0F, -1.0F}, {1.0F, 1.0F}));
    CHECK_FALSE(shieldBlocks({-1.0F, -1.0F}, {-1.0F, -1.0F}));
}

TEST_CASE("Lantern Rush: a shield with no way or an arrow with no flight takes nothing",
          "[lantern_rush][guard]") {
    CHECK_FALSE(shieldBlocks({}, {-1.0F, 0.0F}));
    CHECK_FALSE(shieldBlocks({1.0F, 0.0F}, {}));
    CHECK_FALSE(shieldBlocks({}, {}));
}

TEST_CASE("Lantern Rush: a shield breaks after a few hits and then takes none", "[lantern_rush][guard]") {
    teserra::u32 hits = balance::kGuardHits;
    teserra::u32 taken = 0;
    while (hits > 0) {
        hits = shieldAfterHit(hits);
        ++taken;
    }
    CHECK(taken == balance::kGuardHits);
    CHECK(shieldAfterHit(0) == 0);
    CHECK(balance::kGuardHits >= 2);
}

TEST_CASE("Lantern Rush: shield goblins join after the wisps and the brutes, in a slice of their own",
          "[lantern_rush][guard]") {
    constexpr float kWispShare = 0.35F;
    // After the wisps (2.5) and the brutes (5), and the demo sooner than a round.
    CHECK(balance::kGuardFromHeat > 5.0F);
    CHECK(balance::kDemoGuardFromHeat < balance::kGuardFromHeat);
    CHECK_FALSE(guardJoins(6.9F, balance::kGuardFromHeat, 0.4F, kWispShare));
    CHECK(guardJoins(7.0F, balance::kGuardFromHeat, 0.4F, kWispShare));
    // Their slice sits above the wisps', so the wisps and the brutes keep theirs.
    CHECK_FALSE(guardJoins(9.0F, balance::kGuardFromHeat, 0.34F, kWispShare));
    CHECK(guardJoins(9.0F, balance::kGuardFromHeat, kWispShare, kWispShare));
    CHECK_FALSE(guardJoins(9.0F, balance::kGuardFromHeat, kWispShare + balance::kGuardShare, kWispShare));
    CHECK_FALSE(guardJoins(9.0F, balance::kGuardFromHeat, 0.99F, kWispShare));
    // The share over a run of rolls.
    int joined = 0;
    for (int roll = 0; roll < 1000; ++roll) {
        joined +=
            guardJoins(9.0F, balance::kGuardFromHeat, static_cast<float>(roll) / 1000.0F, kWispShare) ? 1 : 0;
    }
    CHECK(joined >= 99);
    CHECK(joined <= 101);
}
