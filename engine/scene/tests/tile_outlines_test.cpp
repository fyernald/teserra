// The outlines of solid tiles (#979): one line round each area, that goes on from chunk to chunk.

#include <teserra/scene/tile_outlines.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace teserra;
using namespace teserra::scene;

namespace {

constexpr TileId kFull = 1;
constexpr TileId kSlope = 2;
constexpr TileId kHalfBottom = 3;
constexpr TileId kOneWay = 4;

TileCollision collision(TileId tile) {
    switch (tileIndex(tile)) {
        case kFull:
            return {.solid = true};
        case kSlope:
            return {.solid = true, .shape = TileShape::Slope};
        case kHalfBottom:
            return {.solid = true, .shape = TileShape::HalfBottom};
        case kOneWay:
            return {.solid = true, .oneWay = true};
        default:
            return {};
    }
}

std::vector<TileOutlineLine> linesOf(const TilemapLayer& layer, IVec2 chunk = {0, 0}) {
    std::vector<TileOutlineLine> lines;
    tileOutlines(layer, chunk, collision, lines);
    return lines;
}

bool hasCorners(const TileOutlineLine& line, const std::vector<Vec2>& corners) {
    return line.points.size() == corners.size() && std::ranges::all_of(corners, [&](Vec2 corner) {
               return std::ranges::find(line.points, corner) != line.points.end();
           });
}

// The area a closed line goes round, positive when that is counter-clockwise.
f32 areaOf(const TileOutlineLine& line) {
    f32 twice = 0.0F;
    for (usize i = 0; i < line.points.size(); ++i) {
        const Vec2 a = line.points[i];
        const Vec2 b = line.points[(i + 1) % line.points.size()];
        twice += (a.x * b.y) - (b.x * a.y);
    }
    return twice * 0.5F;
}

} // namespace

TEST_CASE("Tile outlines: one line goes round an area and one round its hole", "[scene][tiles][outlines]") {
    TilemapLayer layer("ground");
    CHECK(linesOf(layer).empty());
    for (i32 y = 2; y < 7; ++y) {
        for (i32 x = 3; x < 10; ++x) {
            layer.setTile({x, y}, kFull);
        }
    }
    std::vector<TileOutlineLine> lines = linesOf(layer);
    REQUIRE(lines.size() == 1);
    CHECK(lines[0].closed);
    CHECK(hasCorners(lines[0], {{3.0F, 2.0F}, {10.0F, 2.0F}, {10.0F, 7.0F}, {3.0F, 7.0F}}));
    CHECK(areaOf(lines[0]) == 35.0F);

    layer.setTile({5, 4}, kNoTile);
    lines = linesOf(layer);
    REQUIRE(lines.size() == 2);
    CHECK(std::min(areaOf(lines[0]), areaOf(lines[1])) == -1.0F);
    CHECK(std::max(areaOf(lines[0]), areaOf(lines[1])) == 35.0F);
}

TEST_CASE("Tile outlines: shapes join their neighbours", "[scene][tiles][outlines]") {
    TilemapLayer layer("ground");
    // A half tile, a full one and a slope down from it.
    layer.setTile({0, 0}, kHalfBottom);
    layer.setTile({1, 0}, kFull);
    layer.setTile({2, 0}, kSlope | kTileFlipX);
    std::vector<TileOutlineLine> lines = linesOf(layer);
    REQUIRE(lines.size() == 1);
    CHECK(hasCorners(lines[0],
                     {{0.0F, 0.0F}, {3.0F, 0.0F}, {2.0F, 1.0F}, {1.0F, 1.0F}, {1.0F, 0.5F}, {0.0F, 0.5F}}));

    // Areas that touch at a corner are two.
    TilemapLayer diagonal("ground");
    diagonal.setTile({4, 4}, kFull);
    diagonal.setTile({5, 5}, kFull);
    diagonal.setTile({6, 4}, kFull);
    lines = linesOf(diagonal);
    REQUIRE(lines.size() == 3);
    for (const TileOutlineLine& line : lines) {
        CHECK(areaOf(line) == 1.0F);
    }
    // One slope alone: a triangle.
    TilemapLayer slope("ground");
    slope.setTile({0, 0}, kSlope);
    lines = linesOf(slope);
    REQUIRE(lines.size() == 1);
    CHECK(areaOf(lines[0]) == 0.5F);
}

TEST_CASE("Tile outlines: lines go on in the next chunk", "[scene][tiles][outlines]") {
    TilemapLayer layer("ground");
    for (i32 x = -40; x < 40; ++x) {
        layer.setTile({x, 3}, kFull);
    }
    const std::vector<TileOutlineLine> lines = linesOf(layer, {-1, 0});
    REQUIRE(lines.size() == 2); // the top and the bottom, and no wall at the edge of the chunk
    for (const TileOutlineLine& line : lines) {
        CHECK_FALSE(line.closed);
        REQUIRE(line.points.size() == 2);
        REQUIRE(line.before.has_value());
        REQUIRE(line.after.has_value());
        CHECK(std::abs(line.points[0].x - line.points[1].x) == 32.0F);
        CHECK(line.before.value_or(Vec2{0.0F}).y == line.points[0].y);
        CHECK(line.after.value_or(Vec2{0.0F}).y == line.points[1].y);
    }
    // The end of the floor is a corner within a line.
    const std::vector<TileOutlineLine> end = linesOf(layer, {1, 0});
    REQUIRE(end.size() == 1);
    CHECK(hasCorners(end[0], {{32.0F, 3.0F}, {40.0F, 3.0F}, {40.0F, 4.0F}, {32.0F, 4.0F}}));
    CHECK(end[0].before == Vec2{31.5F, 3.0F});
    CHECK(end[0].after == Vec2{31.5F, 4.0F});
}

TEST_CASE("Tile outlines: one-way tiles have a top only", "[scene][tiles][outlines]") {
    TilemapLayer layer("ground");
    for (i32 x = 2; x < 6; ++x) {
        layer.setTile({x, 1}, kOneWay);
    }
    layer.setTile({6, 1}, kFull);
    std::vector<TileOutlineLine> lines = linesOf(layer);
    REQUIRE(lines.size() == 2);
    const TileOutlineLine& top = lines[0].oneWay ? lines[0] : lines[1];
    const TileOutlineLine& solid = lines[0].oneWay ? lines[1] : lines[0];
    CHECK(top.oneWay);
    CHECK_FALSE(top.closed);
    CHECK(top.points == std::vector<Vec2>{{6.0F, 2.0F}, {2.0F, 2.0F}});
    CHECK_FALSE(solid.oneWay);
    CHECK(areaOf(solid) == 1.0F); // all round, as the one-way tile beside it covers nothing
}
