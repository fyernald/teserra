// The island's trials (#519): the schedule, the night's price and prize, and where the storm strikes.

#include "trials.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <optional>

using namespace lantern;

TEST_CASE("Lantern Rush: the trials take turns, a night first", "[lantern_rush][trials]") {
    CHECK(trialAt(0) == Trial::Night);
    CHECK(trialAt(1) == Trial::Storm);
    CHECK(trialAt(2) == Trial::Night);
    CHECK(trialAt(7) == Trial::Storm);
}

TEST_CASE("Lantern Rush: a trial starts when due, never over another or a chief's weather",
          "[lantern_rush][trials]") {
    CHECK_FALSE(trialStarts(99.0F, 100.0F, false, true, false));
    CHECK(trialStarts(100.0F, 100.0F, false, true, false));
    CHECK(trialStarts(130.0F, 100.0F, false, true, false)); // it waited for the sky
    CHECK_FALSE(trialStarts(100.0F, 100.0F, true, true, false));
    CHECK_FALSE(trialStarts(100.0F, 100.0F, false, false, false));
    CHECK_FALSE(trialStarts(100.0F, 100.0F, false, true, true));
    // One goes on until its time is up or a chief's weather comes.
    CHECK(trialHolds(10.0F, true, false));
    CHECK_FALSE(trialHolds(0.0F, true, false));
    CHECK_FALSE(trialHolds(10.0F, false, false));
    CHECK_FALSE(trialHolds(10.0F, true, true));
    // They are spaced further apart than they last, and the demo is sooner than a round.
    CHECK(balance::kTrialEvery > balance::kTrialSeconds);
    CHECK(balance::kDemoTrialEvery > balance::kDemoTrialSeconds);
    CHECK(balance::kDemoTrialFirst < balance::kTrialFirst);
}

TEST_CASE("Lantern Rush: night makes goblins bolder and gold richer, a storm changes neither",
          "[lantern_rush][trials]") {
    CHECK(trialHit(Trial::Night) == Catch::Approx(1.1F));
    CHECK(trialPace(Trial::Night) == Catch::Approx(1.1F));
    CHECK(trialHit(Trial::Storm) == 1.0F);
    CHECK(trialPace(Trial::Storm) == 1.0F);
    CHECK(trialHit(std::nullopt) == 1.0F);
    CHECK(trialPace(std::nullopt) == 1.0F);
}

TEST_CASE("Lantern Rush: night gold is half as much again over a run, in whole bags",
          "[lantern_rush][trials]") {
    float carry = 0.0F;
    // Without the night, nothing changes and nothing is kept.
    CHECK(trialGold(std::nullopt, 3, carry) == 3);
    CHECK(trialGold(Trial::Storm, 3, carry) == 3);
    CHECK(carry == 0.0F);
    // A thousand single bags are worth 1,500, and no bag is worth a fraction.
    unsigned total = 0;
    for (int bag = 0; bag < 1000; ++bag) {
        const unsigned worth = trialGold(Trial::Night, 1, carry);
        CHECK((worth == 1 || worth == 2));
        total += worth;
    }
    CHECK(total == Catch::Approx(1500).margin(1));
    CHECK(carry < 1.0F);
    CHECK(carry >= 0.0F);
    // A bag of four is six.
    float none = 0.0F;
    CHECK(trialGold(Trial::Night, 4, none) == 6);
}

TEST_CASE("Lantern Rush: a strike falls ahead of the bearer's walk", "[lantern_rush][trials]") {
    const teserra::Vec2 bearer{10.0F, 10.0F};
    // The first roll is the way round the spot, the second how far from it: none at zero.
    const teserra::Vec2 right = strikeSpot(bearer, {2.0F, 0.0F}, 0.0F, 0.0F);
    CHECK(right.x == Catch::Approx(10.0F + balance::kStrikeAhead));
    CHECK(right.y == Catch::Approx(10.0F));
    const teserra::Vec2 up = strikeSpot(bearer, {0.0F, -0.5F}, 0.3F, 0.0F);
    CHECK(up.x == Catch::Approx(10.0F));
    CHECK(up.y == Catch::Approx(10.0F - balance::kStrikeAhead));
    // Scattered round it, never farther than kStrikeScatter.
    for (int roll = 0; roll < 100; ++roll) {
        const float turn = static_cast<float>(roll) / 100.0F;
        const float far = static_cast<float>((roll * 37) % 100) / 100.0F;
        const teserra::Vec2 spot = strikeSpot(bearer, {1.0F, 0.0F}, turn, far);
        const float off = std::hypot(spot.x - (10.0F + balance::kStrikeAhead), spot.y - 10.0F);
        CHECK(off <= balance::kStrikeScatter + 0.001F);
    }
    // Standing, it falls round the bearer.
    const teserra::Vec2 standing = strikeSpot(bearer, {}, 0.25F, 1.0F);
    CHECK(std::hypot(standing.x - 10.0F, standing.y - 10.0F) == Catch::Approx(balance::kStrikeScatter));
}

TEST_CASE("Lantern Rush: every strike is marked at least 0.6 seconds before it can hurt",
          "[lantern_rush][trials]") {
    CHECK(balance::kStrikeWarnSeconds >= 0.6F);
    // A strike has fallen before the next one is marked, so the bearer has one to read at a time, mostly.
    CHECK(balance::kStrikeEvery > balance::kStrikeWarnSeconds * 1.5F);
}
