// The trail wall (#496): which cells a drawn line takes, and whether it stands in the way.

#include "wall.hpp"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstdlib>

using namespace lantern;
using teserra::IVec2;
using teserra::Vec2;

namespace {

bool joined(const std::vector<IVec2>& cells) {
    // Every cell after the first touches an earlier one side to side.
    for (std::size_t i = 1; i < cells.size(); ++i) {
        const bool touches =
            std::any_of(cells.begin(), cells.begin() + static_cast<std::ptrdiff_t>(i), [&](IVec2 other) {
                return std::abs(other.x - cells[i].x) + std::abs(other.y - cells[i].y) == 1;
            });
        if (!touches) {
            return false;
        }
    }
    return true;
}

} // namespace

TEST_CASE("Lantern Rush: a drawn line takes the cells under it, in order", "[lantern_rush][wall]") {
    const std::array<Vec2, 2> line{Vec2{2.3F, 4.7F}, Vec2{5.6F, 4.2F}};
    const std::vector<IVec2> cells = wallCells(line, 12);
    REQUIRE(cells.size() == 4);
    CHECK(cells.front() == IVec2{2, 4});
    CHECK(cells.back() == IVec2{5, 4});
    CHECK(joined(cells));
    const std::array<Vec2, 1> dot{Vec2{1.5F, 1.5F}};
    CHECK(wallCells(dot, 12).size() == 1);
    CHECK(wallCells({}, 12).empty());
}

TEST_CASE("Lantern Rush: a slanted or looping line stays joined side to side", "[lantern_rush][wall]") {
    const std::array<Vec2, 2> slant{Vec2{0.5F, 0.5F}, Vec2{5.5F, 5.5F}};
    const std::vector<IVec2> stairs = wallCells(slant, 32);
    CHECK(stairs.size() == 11);
    CHECK(joined(stairs));
    // Out, back over itself and off another way.
    const std::array<Vec2, 4> loop{Vec2{1.5F, 1.5F}, Vec2{4.5F, 1.5F}, Vec2{2.5F, 1.5F}, Vec2{2.5F, 3.5F}};
    const std::vector<IVec2> cells = wallCells(loop, 12);
    CHECK(cells.size() == 6);
    CHECK(joined(cells));
}

TEST_CASE("Lantern Rush: a wall is no longer than its most cells", "[lantern_rush][wall]") {
    const std::array<Vec2, 2> line{Vec2{0.5F, 0.5F}, Vec2{40.5F, 9.5F}};
    const std::vector<IVec2> cells = wallCells(line, balance::kWallCells);
    CHECK(cells.size() == balance::kWallCells);
    CHECK(joined(cells));
}

TEST_CASE("Lantern Rush: the wall knows when it stands between two points", "[lantern_rush][wall]") {
    const std::array<IVec2, 3> wall{IVec2{3, 0}, IVec2{3, 1}, IVec2{3, 2}};
    CHECK(crossesCells({1.0F, 1.5F}, {6.0F, 1.5F}, wall, 0.0F));
    CHECK(crossesCells({1.0F, 0.2F}, {6.0F, 2.8F}, wall, 0.0F));
    CHECK_FALSE(crossesCells({1.0F, 1.5F}, {2.5F, 1.5F}, wall, 0.0F)); // short of it
    CHECK(crossesCells({1.0F, 1.5F}, {2.8F, 1.5F}, wall, 0.4F));       // but not for a wide one
    CHECK_FALSE(crossesCells({1.0F, 4.0F}, {6.0F, 4.0F}, wall, 0.0F)); // past its end
    CHECK_FALSE(crossesCells({5.0F, 0.0F}, {5.0F, 3.0F}, wall, 0.0F)); // alongside
}
