// Simple polygons (part of #591): the signed area, and triangles by ear clipping that cover the polygon
// exactly, in either winding, with a refusal for an outline without area.

#include <teserra/scene/polygon.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <numbers>
#include <vector>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;

namespace {

// The sum of the areas of `triangles`, which must each be counterclockwise.
f32 coveredArea(const std::vector<Vec2>& points, const std::vector<u32>& triangles) {
    f32 sum = 0.0F;
    for (usize i = 0; i + 2 < triangles.size(); i += 3) {
        const std::vector<Vec2> corners{points[triangles[i]], points[triangles[i + 1]],
                                        points[triangles[i + 2]]};
        const f32 area = doubleSignedArea(corners);
        CHECK(area > 0.0F);
        sum += area;
    }
    return sum * 0.5F;
}

} // namespace

TEST_CASE("doubleSignedArea: positive counterclockwise, negative clockwise", "[scene][polygon]") {
    const std::vector<Vec2> square{{0.0F, 0.0F}, {2.0F, 0.0F}, {2.0F, 2.0F}, {0.0F, 2.0F}};
    CHECK(doubleSignedArea(square) == Approx(8.0F));
    const std::vector<Vec2> clockwise{square.rbegin(), square.rend()};
    CHECK(doubleSignedArea(clockwise) == Approx(-8.0F));
    CHECK(doubleSignedArea(std::vector<Vec2>{}) == 0.0F);
}

TEST_CASE("triangulatePolygon: a concave polygon in either winding is covered exactly", "[scene][polygon]") {
    // An L: 3 x 3 with the top right 2 x 2 cut out, area 5.
    const std::vector<Vec2> shape{{0.0F, 0.0F}, {3.0F, 0.0F}, {3.0F, 1.0F},
                                  {1.0F, 1.0F}, {1.0F, 3.0F}, {0.0F, 3.0F}};
    std::vector<u32> triangles;
    REQUIRE(triangulatePolygon(shape, triangles));
    CHECK(triangles.size() == 12); // n - 2 triangles
    CHECK(coveredArea(shape, triangles) == Approx(5.0F));

    const std::vector<Vec2> clockwise{shape.rbegin(), shape.rend()};
    std::vector<u32> reversed;
    REQUIRE(triangulatePolygon(clockwise, reversed));
    CHECK(reversed.size() == 12);
    CHECK(coveredArea(clockwise, reversed) == Approx(5.0F));
}

TEST_CASE("triangulatePolygon: points on a straight edge, appended after what is there", "[scene][polygon]") {
    const std::vector<Vec2> square{{0.0F, 0.0F}, {1.0F, 0.0F}, {2.0F, 0.0F}, {2.0F, 2.0F}, {0.0F, 2.0F}};
    std::vector<u32> triangles{7U};
    REQUIRE(triangulatePolygon(square, triangles));
    CHECK(triangles.front() == 7U);
    CHECK(coveredArea(square, std::vector<u32>(triangles.begin() + 1, triangles.end())) == Approx(4.0F));
}

TEST_CASE("triangulatePolygon: an outline without area or with too few points is refused",
          "[scene][polygon]") {
    std::vector<u32> triangles{1U, 2U, 3U};
    CHECK_FALSE(triangulatePolygon(std::vector<Vec2>{{0.0F, 0.0F}, {1.0F, 0.0F}, {2.0F, 0.0F}}, triangles));
    CHECK_FALSE(triangulatePolygon(std::vector<Vec2>{{0.0F, 0.0F}, {1.0F, 0.0F}}, triangles));
    CHECK(triangles == std::vector<u32>{1U, 2U, 3U}); // as it was
}

TEST_CASE("triangulatePolygon: a circle of many points", "[scene][polygon]") {
    std::vector<Vec2> circle;
    constexpr usize kCount = 64;
    for (usize i = 0; i < kCount; ++i) {
        const f32 angle = static_cast<f32>(i) * 2.0F * std::numbers::pi_v<f32> / static_cast<f32>(kCount);
        circle.emplace_back(std::cos(angle), std::sin(angle));
    }
    std::vector<u32> triangles;
    REQUIRE(triangulatePolygon(circle, triangles));
    CHECK(triangles.size() == (kCount - 2) * 3);
    CHECK(coveredArea(circle, triangles) == Approx(doubleSignedArea(circle) * 0.5F));
}
