// The dash (dash.hpp): how far it carries, how long it keeps the bearer safe and that a wall stops it.

#include "dash.hpp"

#include <teserra/scene/collision.hpp>
#include <teserra/scene/tilemap.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

namespace balance = lantern::balance;
namespace scene = teserra::scene;
using Catch::Approx;
using teserra::Vec2;

TEST_CASE("Lantern Rush: a dash carries its distance whatever the frame rate", "[lantern_rush][dash]") {
    for (const float dt : {1.0F / 30.0F, 1.0F / 60.0F, 1.0F / 240.0F, 1.0F}) {
        lantern::Dash dash;
        REQUIRE(dash.start({0.0F, 2.0F}));
        Vec2 gone{0.0F};
        for (int step = 0; step < 100; ++step) {
            gone += dash.take(dt);
        }
        CHECK(gone.x == Approx(0.0F));
        CHECK(gone.y == Approx(balance::kDashDistance));
    }
}

TEST_CASE("Lantern Rush: a dash waits before the next and keeps safe a little", "[lantern_rush][dash]") {
    lantern::Dash dash;
    CHECK_FALSE(dash.start({0.0F, 0.0F}));
    REQUIRE(dash.start({1.0F, 0.0F}));
    CHECK(dash.safe == balance::kDashSafeSeconds);
    CHECK(balance::kDashSafeSeconds > balance::kDashSeconds);
    CHECK_FALSE(dash.start({1.0F, 0.0F}));
    dash.cool(balance::kDashSafeSeconds);
    CHECK(dash.safe == 0.0F);
    CHECK_FALSE(dash.start({1.0F, 0.0F}));
    dash.cool(balance::kDashWaitSeconds);
    CHECK(dash.start({-1.0F, 0.0F}));
}

TEST_CASE("Lantern Rush: a dash stops at a wall, even in one long step", "[lantern_rush][dash]") {
    constexpr scene::TileId kWall = 1;
    scene::Tilemap map{.tileSize = {1.0F, 1.0F}};
    scene::TilemapLayer& walls = map.addLayer("walls");
    walls.setTile({2, 0}, kWall); // from x = 2 to 3, one thinner than the dash is long
    const scene::TilemapQuery query(map, teserra::Mat4{1.0F});

    lantern::Dash dash;
    REQUIRE(dash.start({1.0F, 0.0F}));
    const teserra::Aabb feet{{0.2F, 0.3F, 0.0F}, {0.8F, 0.7F, 0.0F}};
    const scene::MoveResult moved = scene::moveAgainstTiles(
        query, walls, [](scene::TileId tile) { return tile == kWall; }, feet, dash.take(1.0F));
    CHECK(moved.hitX);
    CHECK(moved.moved.x == Approx(2.0F - 0.8F));
}
