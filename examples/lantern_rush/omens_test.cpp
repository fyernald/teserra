// The island's omens (#498): their turns, where the ring and the stampede start and how the treasure goblin
// flees.

#include "omens.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace lantern;
using Catch::Approx;
using teserra::Vec2;

TEST_CASE("Lantern Rush: the omens take turns", "[lantern_rush][omens]") {
    CHECK(omenAt(0) == Omen::Ring);
    CHECK(omenAt(1) == Omen::Stampede);
    CHECK(omenAt(2) == Omen::Treasure);
    CHECK(omenAt(3) == Omen::Ring);
}

TEST_CASE("Lantern Rush: a ring closes from every side", "[lantern_rush][omens]") {
    const Vec2 center{10.0F, 20.0F};
    const Vec2 right = ringSpot(center, 0, 8, 8.0F);
    CHECK(right.x == Approx(18.0F));
    CHECK(right.y == Approx(20.0F));
    const Vec2 top = ringSpot(center, 2, 8, 8.0F);
    CHECK(top.x == Approx(10.0F).margin(0.001));
    CHECK(top.y == Approx(26.0F)); // flattened
    const Vec2 left = ringSpot(center, 4, 8, 8.0F);
    CHECK(left.x == Approx(2.0F));
}

TEST_CASE("Lantern Rush: a stampede starts behind and runs across", "[lantern_rush][omens]") {
    const Vec2 center{50.0F, 50.0F};
    const Vec2 way{1.0F, 0.0F};
    for (teserra::u32 i = 0; i < balance::kStampedeGoblins; ++i) {
        const Vec2 at = stampedeSpot(center, way, i);
        CHECK(at.x <= center.x - balance::kStampedeFrom + 0.001F);
        CHECK(std::abs(at.y - center.y) < 6.0F);
    }
    CHECK(stampedeSpot(center, way, 0).y != stampedeSpot(center, way, 1).y);
}

TEST_CASE("Lantern Rush: the treasure goblin flees, round what is in its way", "[lantern_rush][omens]") {
    const Vec2 from{5.0F, 0.0F};
    const Vec2 bearer{0.0F, 0.0F};
    const Vec2 open = fleeWay(from, bearer, [](Vec2) { return true; });
    CHECK(open.x == Approx(1.0F));
    CHECK(open.y == Approx(0.0F).margin(0.001));
    // A wall to the east: it turns aside but not back.
    const Vec2 turned = fleeWay(from, bearer, [](Vec2 at) { return at.x < 6.2F; });
    CHECK(turned.x < 0.8F);
    CHECK(turned.x > -0.2F);
    CHECK(std::abs(turned.y) > 0.6F); // the least turn that is free
    // Cornered: away anyway.
    CHECK(fleeWay(from, bearer, [](Vec2) { return false; }).x == Approx(1.0F));
}

TEST_CASE("Lantern Rush: the treasure goblin stays slower than the bearer", "[lantern_rush][omens]") {
    // A goblin sped up to the crowd's cap (#508) still flees slower than the bearer walks.
    CHECK(boltingSpeed(balance::kEnemySpeedCap, balance::kTreasureSpeed, true) < balance::kSpeed);
    // A slow one keeps its own pace, and a stampede is not held back.
    CHECK(boltingSpeed(2.0F, balance::kTreasureSpeed, true) == Approx(2.0F * balance::kTreasureSpeed));
    CHECK(boltingSpeed(balance::kEnemySpeedCap, balance::kStampedeSpeed, false) > balance::kSpeed);
}
