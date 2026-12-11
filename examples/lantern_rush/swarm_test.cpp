// The Swarm card's rules (#441): how often, how many and how a spark bends toward its goblin.

#include "swarm.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace lantern;
using Catch::Approx;

TEST_CASE("Lantern Rush: a swarm comes sooner and bigger with each level", "[lantern_rush][swarm]") {
    CHECK(balance::swarmSize(0) == 0);
    CHECK(balance::swarmSize(1) == 3);
    CHECK(balance::swarmSize(kSwarmLevels) == 7);
    CHECK(balance::swarmSize(99) == 7);
    CHECK(balance::swarmInterval(1) == Approx(4.5F));
    CHECK(balance::swarmInterval(kSwarmLevels) == Approx(2.5F));
    // Level 0 is read as the first.
    CHECK(balance::swarmInterval(0) == Approx(4.5F));
    CHECK(balance::swarmDamage(2) > balance::swarmDamage(1));
}

TEST_CASE("Lantern Rush: a spark keeps its speed while it bends toward a goblin", "[lantern_rush][swarm]") {
    SwarmVelocity velocity{.x = balance::kSwarmSpeed, .y = 0.0F};
    // The goblin lies straight up.
    for (int step = 0; step < 120; ++step) {
        velocity = homeIn(velocity, 0.0F, 3.0F, 1.0F / 60.0F);
        CHECK(std::sqrt((velocity.x * velocity.x) + (velocity.y * velocity.y)) ==
              Approx(balance::kSwarmSpeed).epsilon(1e-3));
    }
    CHECK(velocity.x == Approx(0.0F).margin(0.05F));
    CHECK(velocity.y == Approx(balance::kSwarmSpeed).epsilon(1e-2));
}

TEST_CASE("Lantern Rush: a spark with no goblin to seek flies on", "[lantern_rush][swarm]") {
    const SwarmVelocity velocity{.x = 3.0F, .y = -4.0F};
    const SwarmVelocity same = homeIn(velocity, 0.0F, 0.0F, 0.016F);
    CHECK(same.x == Approx(3.0F));
    CHECK(same.y == Approx(-4.0F));
}

TEST_CASE("Lantern Rush: a spark that stopped is sent toward its goblin", "[lantern_rush][swarm]") {
    // Turning fully round (a goblin straight behind) must not leave it without a direction.
    const SwarmVelocity back = homeIn({.x = 5.0F, .y = 0.0F}, -2.0F, 0.0F, 1.0F);
    CHECK(back.x == Approx(-balance::kSwarmSpeed));
}

TEST_CASE("Lantern Rush: the Hive sends more sparks and each hits harder", "[lantern_rush][swarm]") {
    CHECK(balance::swarmSize(3, true) == balance::swarmSize(3) + balance::kHiveSparks);
    CHECK(balance::swarmSize(0, true) == 0);
    CHECK(balance::swarmDamage(3, true) == Approx(balance::swarmDamage(3) * balance::kHiveDamage));
}
