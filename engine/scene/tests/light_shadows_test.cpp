// 2D light shadows (ADR-0047): the visibility polygon of a light's square past occluder edges, as triangles,
// and the points of a soft light's source.

#include <teserra/scene/light_shadows.hpp>

#include <teserra/test/allocation_counter.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <span>
#include <vector>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;

namespace {

f32 cross(Vec2 a, Vec2 b) {
    return a.x * b.y - a.y * b.x;
}

// The area of the triangles; true too that each is counterclockwise.
f32 areaOf(const std::vector<Vec2>& triangles, bool& counterclockwise) {
    f32 total = 0.0F;
    counterclockwise = true;
    for (usize each = 0; each + 2 < triangles.size(); each += 3) {
        const f32 twice = cross(triangles[each + 1] - triangles[each], triangles[each + 2] - triangles[each]);
        counterclockwise = counterclockwise && twice > 0.0F;
        total += 0.5F * twice;
    }
    return total;
}

// Whether `point` is inside one of the triangles.
bool lit(const std::vector<Vec2>& triangles, Vec2 point) {
    for (usize each = 0; each + 2 < triangles.size(); each += 3) {
        const Vec2 a = triangles[each];
        const Vec2 b = triangles[each + 1];
        const Vec2 c = triangles[each + 2];
        if (cross(b - a, point - a) >= 0.0F && cross(c - b, point - b) >= 0.0F &&
            cross(a - c, point - c) >= 0.0F) {
            return true;
        }
    }
    return false;
}

struct Traced {
    std::vector<Vec2> triangles;
    f32 area = 0.0F;
    bool counterclockwise = false;
};

Traced trace(Vec2 origin, LightSquare square, std::span<const OccluderEdge> edges) {
    Traced traced;
    LightVisibilityScratch scratch;
    lightVisibility(origin, square, edges, traced.triangles, scratch);
    traced.area = areaOf(traced.triangles, traced.counterclockwise);
    return traced;
}

} // namespace

TEST_CASE("Light shadows: with nothing in the way the light covers its whole square",
          "[scene][lights][shadows]") {
    const Traced open = trace({10.0F, 20.0F}, {.center = {10.0F, 20.0F}, .radius = 4.0F}, {});
    CHECK(open.area == Approx(64.0F));
    CHECK(open.counterclockwise);
    CHECK(open.triangles.size() % 3 == 0);

    // An edge far away changes nothing.
    const std::array far{OccluderEdge{.a = {100.0F, 0.0F}, .b = {100.0F, 5.0F}}};
    CHECK(trace({10.0F, 20.0F}, {.center = {10.0F, 20.0F}, .radius = 4.0F}, far).area == Approx(64.0F));

    // From off-center, the square is still the whole of it.
    CHECK(trace({12.0F, 17.0F}, {.center = {10.0F, 20.0F}, .radius = 4.0F}, {}).area == Approx(64.0F));
}

TEST_CASE("Light shadows: a wall leaves its shadow out, and what is beside it lit",
          "[scene][lights][shadows]") {
    // A wall at x = 2 from y = -1 to 1: its shadow runs to the square's side at x = 4, from y = -2 to 2, a
    // trapezoid of (2 + 4) / 2 * 2 = 6.
    const std::array wall{OccluderEdge{.a = {2.0F, -1.0F}, .b = {2.0F, 1.0F}}};
    const Traced shadowed = trace({0.0F, 0.0F}, {.center = {0.0F, 0.0F}, .radius = 4.0F}, wall);
    CHECK(shadowed.area == Approx(58.0F).epsilon(1e-3));
    CHECK(shadowed.counterclockwise);
    CHECK(lit(shadowed.triangles, {1.0F, 0.0F}));       // in front of the wall
    CHECK_FALSE(lit(shadowed.triangles, {3.0F, 0.0F})); // behind it
    CHECK_FALSE(lit(shadowed.triangles, {3.9F, 1.9F}));
    CHECK(lit(shadowed.triangles, {3.0F, 2.0F}));  // past its end
    CHECK(lit(shadowed.triangles, {-3.0F, 0.0F})); // the other way

    // A box around the light keeps it in.
    const std::array box{OccluderEdge{.a = {-1.0F, -1.0F}, .b = {1.0F, -1.0F}},
                         OccluderEdge{.a = {1.0F, -1.0F}, .b = {1.0F, 1.0F}},
                         OccluderEdge{.a = {1.0F, 1.0F}, .b = {-1.0F, 1.0F}},
                         OccluderEdge{.a = {-1.0F, 1.0F}, .b = {-1.0F, -1.0F}}};
    const Traced boxed = trace({0.0F, 0.0F}, {.center = {0.0F, 0.0F}, .radius = 4.0F}, box);
    CHECK(boxed.area == Approx(4.0F).epsilon(1e-3));
    CHECK_FALSE(lit(boxed.triangles, {2.0F, 0.0F}));
}

TEST_CASE(
    "Light shadows: an edge that crosses the square is cut to it, and one through the light blocks half",
    "[scene][lights][shadows]") {
    // A long wall at x = 2 across the whole square: everything past it is dark.
    const std::array across{OccluderEdge{.a = {2.0F, -50.0F}, .b = {2.0F, 50.0F}}};
    const Traced cut = trace({0.0F, 0.0F}, {.center = {0.0F, 0.0F}, .radius = 4.0F}, across);
    CHECK(cut.area == Approx(48.0F).epsilon(1e-3)); // x from -4 to 2, y from -4 to 4
    CHECK_FALSE(lit(cut.triangles, {3.0F, -3.5F}));

    // Outside the square the light gives nothing.
    CHECK(trace({9.0F, 0.0F}, {.center = {0.0F, 0.0F}, .radius = 4.0F}, {}).triangles.empty());
    CHECK(trace({0.0F, 0.0F}, {.center = {0.0F, 0.0F}, .radius = 0.0F}, {}).triangles.empty());
}

TEST_CASE("Light shadows: a soft light's source points spread over its disk", "[scene][lights][shadows]") {
    const Vec2 center{3.0F, -2.0F};
    CHECK(shadowSamplePoint(center, 0.5F, 0, 1) == center);
    CHECK(shadowSamplePoint(center, 0.0F, 2, 4) == center);
    std::vector<Vec2> points;
    for (u32 each = 0; each < 8; ++each) {
        const Vec2 point = shadowSamplePoint(center, 0.5F, each, 8);
        CHECK(math::length(point - center) <= 0.5F + 1e-5F);
        for (const Vec2 other : points) {
            CHECK(math::length(point - other) > 0.05F); // no two the same
        }
        points.push_back(point);
    }
}

TEST_CASE("Light shadows: a steady trace allocates nothing once its memory has grown",
          "[scene][lights][shadows][allocation]") {
    std::vector<OccluderEdge> edges;
    for (u32 each = 0; each < 50; ++each) {
        const u32 column = each % 10;
        const u32 row = each / 10;
        const f32 x = static_cast<f32>(column) - 5.0F;
        const f32 y = static_cast<f32>(row) - 2.0F;
        edges.push_back({.a = {x, y}, .b = {x + 0.4F, y}});
    }
    std::vector<Vec2> triangles;
    LightVisibilityScratch scratch;
    lightVisibility({0.1F, 0.3F}, {.center = {0.0F, 0.0F}, .radius = 6.0F}, edges, triangles, scratch);
    const usize vertices = triangles.size();
    CHECK(vertices > 0);
    u64 allocations = 0;
    {
        const test::AllocationCounter counter;
        triangles.clear();
        lightVisibility({0.1F, 0.3F}, {.center = {0.0F, 0.0F}, .radius = 6.0F}, edges, triangles, scratch);
        allocations = counter.count();
    }
    CHECK(triangles.size() == vertices);
    CHECK(allocations == 0);
}
