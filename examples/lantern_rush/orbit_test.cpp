// The Orbit card's rules (#441): how many orbs, where they are and what they stop.

#include "orbit.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace lantern;
using Catch::Approx;

TEST_CASE("Lantern Rush: the Orbit card has two orbs at first and one more with each level",
          "[lantern_rush][orbit]") {
    CHECK(balance::orbCount(0) == 0);
    CHECK(balance::orbCount(1) == 2);
    CHECK(balance::orbCount(2) == 3);
    CHECK(balance::orbCount(kOrbitLevels - 1) == balance::kMaxOrbs - 1);
    CHECK(balance::orbCount(kOrbitLevels) == balance::kMaxOrbs);
    // Never more than there are orbs to show.
    CHECK(balance::orbCount(50) == balance::kMaxOrbs);
}

TEST_CASE("Lantern Rush: an orb hurts more with each level", "[lantern_rush][orbit]") {
    CHECK(balance::orbDamage(2) > balance::orbDamage(1));
    CHECK(balance::orbDamage(1) == Approx(3.5F));
}

TEST_CASE("Lantern Rush: the orbs circle at one distance, evenly spread", "[lantern_rush][orbit]") {
    for (teserra::u32 index = 0; index < 4; ++index) {
        const OrbStep step = orbStep(index, 4, 0.13F);
        CHECK(std::sqrt((step.x * step.x) + (step.y * step.y)) == Approx(balance::kOrbitRadius));
    }
    // Two orbs sit opposite each other.
    const OrbStep first = orbStep(0, 2, 0.0F);
    const OrbStep second = orbStep(1, 2, 0.0F);
    CHECK(first.x == Approx(-second.x).margin(1e-4));
    CHECK(first.y == Approx(-second.y).margin(1e-4));
    // A whole turn brings them back.
    const OrbStep turned = orbStep(0, 3, 2.0F);
    const OrbStep plain = orbStep(0, 3, 0.0F);
    CHECK(turned.x == Approx(plain.x).margin(1e-4));
    CHECK(turned.y == Approx(plain.y).margin(1e-4));
}

TEST_CASE("Lantern Rush: an orb stops a blob that comes within its reach", "[lantern_rush][orbit]") {
    CHECK(orbBlocks(0.0F));
    CHECK(orbBlocks(balance::kOrbBlockReach));
    CHECK_FALSE(orbBlocks(balance::kOrbBlockReach + 0.01F));
}

TEST_CASE("Lantern Rush: the Guardian Ring adds an orb and makes each hit harder", "[lantern_rush][orbit]") {
    CHECK(balance::orbCount(2, true) == balance::orbCount(2) + 1);
    // Never past the orbs there are to show.
    CHECK(balance::orbCount(kOrbitLevels, true) == balance::kMaxOrbs);
    CHECK(balance::orbCount(0, true) == 0);
    CHECK(balance::orbDamage(3, true) == Approx(balance::orbDamage(3) * balance::kRingDamage));
}
