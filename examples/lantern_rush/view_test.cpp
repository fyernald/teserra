// What the camera shows (#482).

#include "view.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace lantern;
using Catch::Approx;

TEST_CASE("Lantern Rush: the view's width follows the window", "[lantern_rush][view]") {
    CHECK(viewHalf(1280, 720).y == kViewHeight * 0.5F);
    CHECK(viewHalf(1280, 720).x == Approx(kViewHeight * 0.5F * 16.0F / 9.0F));
    CHECK(viewHalf(1000, 1000).x == viewHalf(1000, 1000).y);
    CHECK(viewHalf(0, 0).x == Approx(viewHalf(1280, 720).x));
}

TEST_CASE("Lantern Rush: only what is past the edge and its margin is out of view", "[lantern_rush][view]") {
    const teserra::Vec2 center{10.0F, 20.0F};
    const teserra::Vec2 half{8.0F, 5.0F};
    CHECK_FALSE(outOfView(center, center, half, 0.0F));
    CHECK_FALSE(outOfView(center + teserra::Vec2{8.5F, 0.0F}, center, half, 1.0F));
    CHECK(outOfView(center + teserra::Vec2{9.5F, 0.0F}, center, half, 1.0F));
    CHECK(outOfView(center + teserra::Vec2{-9.5F, 0.0F}, center, half, 1.0F));
    CHECK(outOfView(center + teserra::Vec2{0.0F, 6.5F}, center, half, 1.0F));
}
