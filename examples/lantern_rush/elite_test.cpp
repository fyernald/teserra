// The elites' rules (#441): when one is made, which kind, and what it is worth.

#include "elite.hpp"

#include <catch2/catch_test_macros.hpp>

using namespace lantern;

TEST_CASE("Lantern Rush: elites come late, a demo meets them early", "[lantern_rush][elite]") {
    CHECK(eliteRoll(3.9F, balance::kElitesFromHeat, 0.0F, 0.0F) == Elite::None);
    CHECK(eliteRoll(4.0F, balance::kElitesFromHeat, 0.0F, 0.0F) != Elite::None);
    CHECK(balance::kDemoElitesFromHeat < balance::kElitesFromHeat);
    CHECK(eliteRoll(balance::kDemoElitesFromHeat, balance::kDemoElitesFromHeat, 0.0F, 0.0F) != Elite::None);
}

TEST_CASE("Lantern Rush: a few goblins of the crowd are elites", "[lantern_rush][elite]") {
    CHECK(eliteRoll(9.0F, balance::kElitesFromHeat, balance::kEliteShare - 0.001F, 0.9F) != Elite::None);
    CHECK(eliteRoll(9.0F, balance::kElitesFromHeat, balance::kEliteShare, 0.0F) == Elite::None);
    CHECK(eliteRoll(9.0F, balance::kElitesFromHeat, 0.99F, 0.0F) == Elite::None);
}

TEST_CASE("Lantern Rush: the second roll tells fast elites from tough ones", "[lantern_rush][elite]") {
    CHECK(eliteRoll(9.0F, balance::kElitesFromHeat, 0.0F, 0.1F) == Elite::Fast);
    CHECK(eliteRoll(9.0F, balance::kElitesFromHeat, 0.0F, 0.49F) == Elite::Fast);
    CHECK(eliteRoll(9.0F, balance::kElitesFromHeat, 0.0F, 0.5F) == Elite::Tough);
    CHECK(eliteRoll(9.0F, balance::kElitesFromHeat, 0.0F, 0.99F) == Elite::Tough);
}

TEST_CASE("Lantern Rush: each elite is harder to fell and has a trait", "[lantern_rush][elite]") {
    const EliteSpec fast = eliteSpec(Elite::Fast);
    const EliteSpec tough = eliteSpec(Elite::Tough);
    CHECK(fast.health > 1.0F);
    CHECK(tough.health > fast.health);
    CHECK(fast.speed > 1.0F);
    CHECK(tough.speed < 1.0F);
    CHECK_FALSE(fast.name.empty());
    CHECK(fast.name != tough.name);
    // Not an elite: nothing changes.
    const EliteSpec none = eliteSpec(Elite::None);
    CHECK(none.health == 1.0F);
    CHECK(none.speed == 1.0F);
    CHECK(none.name.empty());
    CHECK(balance::kEliteScale > 1.0F);
}
