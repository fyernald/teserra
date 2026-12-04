// What the elemental arrows leave on a goblin (#461): what stacks, what refreshes and what ends.

#include "status.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace lantern;
using Catch::Approx;

TEST_CASE("Poison stacks up to a most, and every hit starts its time over", "[lantern_rush][status]") {
    Poisoned status;
    for (unsigned hit = 0; hit < balance::kPoisonStacks + 3; ++hit) {
        status.left = 0.1F;
        poison(status, 2);
        CHECK(status.left == balance::kPoisonSeconds);
    }
    CHECK(status.stacks == balance::kPoisonStacks);
    // A tick takes every stack's share; between ticks nothing happens.
    CHECK(tick(status, balance::kPoisonTick * 0.5F) == 0.0F);
    CHECK(tick(status, balance::kPoisonTick * 0.5F) ==
          Approx(static_cast<float>(balance::kPoisonStacks) * balance::poisonDamage(2)));
    CHECK_FALSE(over(status));
    static_cast<void>(tick(status, balance::kPoisonSeconds));
    CHECK(over(status));
}

TEST_CASE("Fire does not stack: the stronger and the longer stay", "[lantern_rush][status]") {
    Burning status;
    ignite(status, 3, 2, balance::kBurnSeconds);
    status.left = 1.5F;
    ignite(status, 1, 0, 0.5F);
    CHECK(status.left == 1.5F);
    CHECK(status.level == 3);
    CHECK(status.spreads == 2);
    CHECK(tick(status, balance::kBurnTick) == Approx(balance::burnDamage(3)));
}

TEST_CASE("Cold slows, freezes on the third hit and then lets go", "[lantern_rush][status]") {
    Chilled status;
    chill(status, 1);
    CHECK(pace(status) == balance::kChillPace);
    chill(status, 1);
    chill(status, 1);
    CHECK(pace(status) == 0.0F);
    tick(status, balance::freezeSeconds(1) + 0.01F);
    CHECK(pace(status) == balance::kChillPace);
    // Just thawed: more hits slow it but cannot freeze it again.
    for (int hit = 0; hit < 6; ++hit) {
        chill(status, 1);
    }
    CHECK(pace(status) == balance::kChillPace);
    // Kept until the immunity is over, although the slow ends first.
    tick(status, balance::kChillSeconds);
    CHECK(pace(status) == 1.0F);
    CHECK(over(status) == (balance::kChillSeconds >= balance::kThawImmunity));
    tick(status, balance::kThawImmunity);
    CHECK(over(status));
}
