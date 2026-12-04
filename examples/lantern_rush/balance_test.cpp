// The crowd's curve (balance.hpp): thin at first, growing with time and the bearer's level.

#include "balance.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

namespace balance = lantern::balance;

TEST_CASE("Lantern Rush: the opening is calm", "[lantern_rush][balance]") {
    // The first seconds at level 1, and a good first minute: a goblin or less a second, a handful at once.
    CHECK(balance::spawnsPerSecond(balance::heat(1, 0.0F)) < 0.5F);
    CHECK(balance::maxAlive(balance::heat(1, 0.0F)) <= 10);
    CHECK(balance::spawnsPerSecond(balance::heat(4, 60.0F)) < 1.2F);
    CHECK(balance::maxAlive(balance::heat(4, 60.0F)) < 30);
}

TEST_CASE("Lantern Rush: the crowd grows with time and level into a horde", "[lantern_rush][balance]") {
    CHECK(balance::heat(1, 120.0F) > balance::heat(1, 60.0F));
    CHECK(balance::heat(13, 60.0F) > balance::heat(1, 60.0F));
    for (int step = 0; step < 40; ++step) {
        const float hot = static_cast<float>(step);
        CHECK(balance::spawnsPerSecond(hot + 1.0F) >= balance::spawnsPerSecond(hot));
        CHECK(balance::maxAlive(hot + 1.0F) >= balance::maxAlive(hot));
    }
    // Ten minutes in, at level 25: a horde.
    CHECK(balance::spawnsPerSecond(balance::heat(25, 600.0F)) > 20.0F);
    CHECK(balance::maxAlive(balance::heat(25, 600.0F)) > 450);
    CHECK(balance::maxAlive(1000.0F) == 600);
    CHECK(balance::spawnsPerSecond(1000.0F) == 30.0F);
}

TEST_CASE("Lantern Rush: levels start cheap and ask for much more later", "[lantern_rush][balance]") {
    CHECK(balance::xpForNextLevel(1) == 5);
    CHECK(balance::xpForNextLevel(10) == 48);
    CHECK(balance::xpForNextLevel(30) == 288);
}

TEST_CASE("Lantern Rush: the crowd hits harder as time passes", "[lantern_rush][balance]") {
    CHECK(balance::contactDamage(1, 0.0F) == balance::kContactDamage + balance::kContactDamagePerShade);
    CHECK(balance::contactDamage(1, 600.0F) > 1.9F * balance::contactDamage(1, 0.0F));
    CHECK(balance::contactDamage(100, 0.0F) == balance::contactDamage(balance::kContactCrowd, 0.0F));
}

TEST_CASE("Lantern Rush: the first levels of an upgrade are as strong as before", "[lantern_rush][balance]") {
    using Catch::Approx;
    CHECK(balance::damageFactor(1) == Approx(1.25F));
    CHECK(balance::damageFactor(5) == Approx(std::pow(1.25F, 5.0F)));
    CHECK(balance::fireInterval(1) == Approx(balance::kFireInterval * balance::kFireIntervalStep));
    CHECK(balance::speed(1) == Approx(balance::kSpeed * balance::kSpeedStep));
    CHECK(balance::pickupRadius(1) == Approx(balance::kPickupRadius * balance::kReachStep));
    CHECK(balance::arrows(3) == 4);
    CHECK(balance::emberDamage(4) == Approx(balance::kEmberDamage + (3.0F * balance::kEmberDamagePerExtra)));
}

TEST_CASE("Lantern Rush: every upgrade can be taken fifty times", "[lantern_rush][balance]") {
    for (unsigned level = 0; level < 50; ++level) {
        // Each level helps or leaves things as they are, and nothing runs away.
        CHECK(balance::damageFactor(level + 1) > balance::damageFactor(level));
        CHECK(balance::damageFactor(level + 1) < 40.0F);
        CHECK(balance::fireInterval(level + 1) <= balance::fireInterval(level));
        CHECK(balance::fireInterval(level + 1) >= balance::kFireIntervalFloor);
        CHECK(balance::speed(level + 1) >= balance::speed(level));
        CHECK(balance::speed(level + 1) <= balance::kSpeed * (1.0F + balance::kSpeedGain));
        CHECK(balance::pickupRadius(level + 1) >= balance::pickupRadius(level));
        CHECK(balance::pickupRadius(level + 1) <= balance::kPickupRadius * (1.0F + balance::kReachGain));
        CHECK(balance::arrowDamage(0, level + 1) >= balance::arrowDamage(0, level));
        CHECK(balance::arrows(level + 1) <= lantern::kMaxArrows);
        CHECK(balance::embers(level + 1) <= lantern::kMaxEmbers);
        CHECK(balance::emberDamage(level + 2) > balance::emberDamage(level + 1));
        CHECK(balance::pulseDamage(level + 2) > balance::pulseDamage(level + 1));
        CHECK(balance::pulseInterval(level + 1) >= 3.5F);
        CHECK(balance::pulseRadius(level + 1) <= 6.0F);
    }
    // Arrows past the most a shot has make all of them stronger.
    CHECK(balance::arrows(50) == lantern::kMaxArrows);
    CHECK(balance::arrowDamage(0, lantern::kMaxArrows) > balance::arrowDamage(0, lantern::kMaxArrows - 1));
}
