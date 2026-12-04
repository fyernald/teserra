// Crowds (#459): the neighbor grid and its cap, bodies parting, the flocking terms, a full way priced into
// the flow field, targets around a ring, and no allocation once the grid has seen its crowd.

#include <teserra/scene/crowd.hpp>

#include <teserra/test/allocation_counter.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <vector>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;

namespace {

f32 nextRandom(u32& seed) {
    seed = (seed * 1103515245U) + 12345U;
    return static_cast<f32>((seed >> 8U) & 0xFFFFU) / 65535.0F;
}

std::vector<u32> neighbors(const CrowdGrid& crowd, Vec2 at, f32 reach, u32 most,
                           u32 skip = CrowdGrid::kNone) {
    std::vector<u32> found;
    crowd.forNeighbors(at, reach, most, skip, [&](u32 index, const CrowdBody&) { found.push_back(index); });
    std::ranges::sort(found);
    return found;
}

} // namespace

TEST_CASE("Crowd: neighbors are those within reach, however far apart the bodies are", "[scene][crowd]") {
    CrowdGrid crowd;
    u32 seed = 3;
    for (int i = 0; i < 400; ++i) {
        // A dense patch, and a few strays far off.
        const f32 spread = i % 97 == 0 ? 50'000.0F : 20.0F;
        crowd.add({.position = {nextRandom(seed) * spread, nextRandom(seed) * spread}, .radius = 0.3F});
    }
    crowd.build(1.0F);
    CHECK(crowd.size() == 400);
    CHECK(u64{crowd.width()} * crowd.height() <= 4096); // larger cells rather than millions of empty ones

    for (u32 probe = 0; probe < 400; probe += 13) {
        const Vec2 at = crowd.body(probe).position;
        std::vector<u32> expected;
        for (u32 other = 0; other < 400; ++other) {
            if (other != probe && math::length(crowd.body(other).position - at) <= 2.5F) {
                expected.push_back(other);
            }
        }
        CHECK(neighbors(crowd, at, 2.5F, 1000, probe) == expected);
    }
}

TEST_CASE("Crowd: a query looks at no more bodies than asked, and not always the same ones",
          "[scene][crowd]") {
    CrowdGrid crowd;
    for (int i = 0; i < 100; ++i) {
        crowd.add({.position = {0.5F, 0.5F}, .radius = 0.4F});
    }
    crowd.build(1.0F);

    std::set<u32> looked;
    for (u32 index = 0; index < 100; ++index) {
        const std::vector<u32> found = neighbors(crowd, {0.5F, 0.5F}, 1.0F, 6, index);
        CHECK(found.size() == 6);
        CHECK_FALSE(std::ranges::binary_search(found, index));
        looked.insert(found.begin(), found.end());
    }
    CHECK(looked.size() == 100); // a packed cell is not seen only through its first few
    CHECK(neighbors(crowd, {0.5F, 0.5F}, 1.0F, 0).empty());
    CHECK(neighbors(crowd, {0.5F, 0.5F}, 1.0F, 1000).size() == 100);
}

TEST_CASE("Crowd: overlapping bodies part, even from the same spot", "[scene][crowd]") {
    CrowdGrid crowd;
    std::vector<Vec2> at(30, Vec2{0.0F});
    u32 seed = 5;
    for (usize i = 2; i < at.size(); ++i) { // the first two stand on one spot
        at[i] = {(nextRandom(seed) - 0.5F) * 2.0F, (nextRandom(seed) - 0.5F) * 2.0F};
    }
    const auto step = [&] {
        crowd.clear();
        for (const Vec2 position : at) {
            crowd.add({.position = position, .radius = 0.3F});
        }
        crowd.build(1.0F);
        for (u32 i = 0; i < at.size(); ++i) {
            at[i] += crowd.separation(i, 32) * 0.5F;
        }
    };
    for (int i = 0; i < 200; ++i) {
        step();
    }
    for (usize i = 0; i < at.size(); ++i) {
        for (usize j = i + 1; j < at.size(); ++j) {
            CHECK(math::length(at[i] - at[j]) >= 0.6F - 0.02F);
        }
    }
}

TEST_CASE("Crowd: the larger body gives way less", "[scene][crowd]") {
    CrowdGrid crowd;
    crowd.add({.position = {0.0F, 0.0F}, .radius = 0.2F});
    crowd.add({.position = {0.5F, 0.0F}, .radius = 0.6F});
    crowd.build(1.0F);
    // 0.3 of overlap: the small one takes three quarters of it.
    CHECK(crowd.separation(0).x == Approx(-0.225F));
    CHECK(crowd.separation(1).x == Approx(0.075F));
}

TEST_CASE("Crowd: steering follows the way asked and the flock", "[scene][crowd]") {
    CrowdGrid crowd;
    const auto heading = [&](Vec2 desired, const CrowdSteering& steering) {
        crowd.build(1.0F);
        return crowd.steer(0, desired, steering);
    };
    crowd.add({.position = {0.0F, 0.0F}, .radius = 0.3F});
    CHECK(heading({1.0F, 0.0F}, {}) == Vec2{1.0F, 0.0F}); // alone
    CHECK(heading({0.0F, 0.0F}, {}) == Vec2{0.0F, 0.0F});

    // A neighbor close on the right: head left of it.
    crowd.add({.position = {0.4F, 0.0F}, .radius = 0.3F, .velocity = {0.0F, 2.0F}});
    CHECK(heading({0.0F, 0.0F}, {.separation = 1.0F, .alignment = 0.0F, .cohesion = 0.0F}).x < 0.0F);
    // Alignment: along the neighbor's way.
    const Vec2 aligned = heading({0.0F, 0.0F}, {.separation = 0.0F, .alignment = 0.5F, .cohesion = 0.0F});
    CHECK(aligned.x == Approx(0.0F));
    CHECK(aligned.y == Approx(0.5F));
    // Cohesion: toward it.
    CHECK(heading({0.0F, 0.0F}, {.separation = 0.0F, .alignment = 0.0F, .cohesion = 0.5F}).x > 0.0F);
    // Beyond sight it does not count.
    CHECK(
        heading({0.0F, 0.0F},
                {.separation = 0.0F, .alignment = 1.0F, .cohesion = 1.0F, .spacing = 0.0F, .sight = 0.2F}) ==
        Vec2{0.0F, 0.0F});
    // Never longer than 1.
    CHECK(math::length(heading({1.0F, 0.0F}, {.flow = 10.0F})) == Approx(1.0F));
}

TEST_CASE("Crowd: a full corridor sends the flow field the other way", "[scene][crowd][flow]") {
    // 11 x 7 cells, a wall at x = 5 with a gap in the middle row (the short way) and one at the top.
    NavGrid grid(11, 7);
    for (i32 y = 0; y < 7; ++y) {
        if (y != 3 && y != 6) {
            grid.setBlocked({5, y});
        }
    }
    FlowField field;
    const Vec2 goal{9.5F, 3.5F};
    field.build(grid, goal);
    CHECK(field.direction({4, 3}) == Vec2{1.0F, 0.0F}); // straight through

    CrowdGrid crowd;
    for (i32 x = 4; x <= 6; ++x) {
        for (int i = 0; i < 12; ++i) {
            crowd.add({.position = {static_cast<f32>(x) + 0.5F, 3.5F}});
        }
    }
    crowd.build();
    const u64 before = grid.revision();
    crowd.applyCongestion(grid, {.freeBodies = 2, .costPerBody = 10});
    CHECK(grid.revision() != before);
    CHECK(grid.extraCost({5, 3}) == 100);
    CHECK(grid.extraCost({3, 3}) == 0);
    field.build(grid, goal);
    // From in front of the wall, up toward the top gap.
    CHECK(field.direction({3, 3}).y > 0.0F);

    // The same crowd again changes nothing; without it the way is straight again.
    const u64 priced = grid.revision();
    crowd.applyCongestion(grid, {.freeBodies = 2, .costPerBody = 10});
    CHECK(grid.revision() == priced);
    crowd.clear();
    crowd.build();
    crowd.applyCongestion(grid);
    field.build(grid, goal);
    CHECK(field.direction({4, 3}) == Vec2{1.0F, 0.0F});
}

TEST_CASE("Crowd: extra costs add to the way and are capped", "[scene][crowd][flow]") {
    NavGrid grid(4, 1);
    grid.setExtraCost({1, 0}, 25);
    grid.setExtraCost({9, 9}, 25); // outside: ignored
    FlowField field;
    field.build(grid, Vec2{3.5F, 0.5F});
    CHECK(field.cost({2, 0}) == 10);
    CHECK(field.cost({1, 0}) == 20);
    CHECK(field.cost({0, 0}) == 55); // two steps and the 25 of the cell between

    CrowdGrid crowd;
    for (int i = 0; i < 100; ++i) {
        crowd.add({.position = {0.5F, 0.5F}});
    }
    crowd.build();
    crowd.applyCongestion(grid, {.freeBodies = 0, .costPerBody = 100, .maxCost = 255});
    CHECK(grid.extraCost({0, 0}) == 255);
    CHECK(grid.extraCost({1, 0}) == 0);  // replaced what was set before
    field.build(grid, Vec2{0.5F, 0.5F}); // the costliest step still searches in order
    CHECK(field.cost({1, 0}) == 265);
    CHECK(field.cost({3, 0}) == 285);
}

TEST_CASE("Crowd: ring targets surround the target", "[scene][crowd]") {
    std::array<int, 4> quarters{};
    for (u32 index = 0; index < 40; ++index) {
        const Vec2 point = ringTarget({10.0F, -4.0F}, 3.0F, index);
        const Vec2 offset = point - Vec2{10.0F, -4.0F};
        CHECK(math::length(offset) == Approx(3.0F));
        CHECK(point == ringTarget({10.0F, -4.0F}, 3.0F, index));
        ++quarters[(offset.x > 0.0F ? 0U : 1U) + (offset.y > 0.0F ? 0U : 2U)];
    }
    for (const int quarter : quarters) {
        CHECK(quarter >= 7);
    }
}

TEST_CASE("Crowd: a grid that has seen its crowd allocates nothing", "[scene][crowd][allocation]") {
    CrowdGrid crowd;
    NavGrid grid(32, 32);
    u32 seed = 9;
    std::vector<Vec2> at(1000);
    for (Vec2& position : at) {
        position = {nextRandom(seed) * 32.0F, nextRandom(seed) * 32.0F};
    }
    f32 sum = 0.0F;
    const auto frame = [&] {
        crowd.clear();
        for (const Vec2 position : at) {
            crowd.add({.position = position, .radius = 0.4F});
        }
        crowd.build(1.0F);
        for (u32 i = 0; i < at.size(); ++i) {
            sum += crowd.separation(i).x + crowd.steer(i, {1.0F, 0.0F}).y;
        }
        crowd.applyCongestion(grid);
    };
    frame();
    frame();
    u64 allocations = 0;
    {
        const test::AllocationCounter counter;
        frame();
        allocations = counter.count();
    }
    CHECK(allocations == 0);
    CHECK(std::isfinite(sum));

    crowd.clear();
    crowd.build();
    CHECK(neighbors(crowd, {1.0F, 1.0F}, 5.0F, 10).empty());
    CHECK(crowd.count({0, 0}) == 0);
}
