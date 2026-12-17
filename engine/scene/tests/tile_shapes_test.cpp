// Tile shapes in the tile sweep (ADR-0036): the flips turn each shape, boxes walk up and down slopes and stop
// at steep ones, land on half tiles and one-way tiles from above and pass through one-way tiles from below,
// and come out of shaped tiles.

#include <teserra/core/math.hpp>
#include <teserra/scene/collision.hpp>
#include <teserra/scene/tile_queries.hpp>
#include <teserra/scene/tilemap.hpp>
#include <teserra/test/allocation_counter.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <optional>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;

namespace {

// The tiles of the test maps; a flipped tile keeps its index.
constexpr TileId kFull = 1;
constexpr TileId kSlope = 2;
constexpr TileId kSlopeLow = 3;
constexpr TileId kSlopeHigh = 4;
constexpr TileId kHalfBottom = 5;
constexpr TileId kHalfTop = 6;
constexpr TileId kOneWay = 7;
constexpr TileId kOneWaySlope = 8;

TileCollision collision(TileId tile) {
    switch (tileIndex(tile)) {
        case kFull:
            return {.solid = true};
        case kSlope:
            return {.solid = true, .shape = TileShape::Slope};
        case kSlopeLow:
            return {.solid = true, .shape = TileShape::SlopeLow};
        case kSlopeHigh:
            return {.solid = true, .shape = TileShape::SlopeHigh};
        case kHalfBottom:
            return {.solid = true, .shape = TileShape::HalfBottom};
        case kHalfTop:
            return {.solid = true, .shape = TileShape::HalfTop};
        case kOneWay:
            return {.solid = true, .oneWay = true};
        case kOneWaySlope:
            return {.solid = true, .shape = TileShape::Slope, .oneWay = true};
        default:
            return {};
    }
}

// A floor of full tiles along y = -1 from x = -20 to 39.
struct Level {
    Level() {
        map.addLayer("ground");
        for (i32 x = -20; x < 40; ++x) {
            layer().setTile({x, -1}, kFull);
        }
    }
    TilemapLayer& layer() { return map.layers[0]; }
    [[nodiscard]] TilemapQuery query() const { return {map, Mat4{1.0F}}; }

    Tilemap map{.tileSize = {1.0F, 1.0F}};
};

Aabb boxAt(f32 centerX, f32 bottom, f32 size = 0.8F) {
    const f32 half = size * 0.5F;
    return {.min = {centerX - half, bottom, 0.0F}, .max = {centerX + half, bottom + size, 0.0F}};
}

void shift(Aabb& box, Vec2 by) {
    box.min += Vec3{by, 0.0F};
    box.max += Vec3{by, 0.0F};
}

// Whether the box is inside a tile (by more than a hair).
bool inside(const Level& level, const Aabb& box) {
    const Aabb shrunk{box.min + Vec3{1e-3F, 1e-3F, 0.0F}, box.max - Vec3{1e-3F, 1e-3F, 0.0F}};
    return pushOutOfTiles(level.query(), level.map.layers[0], collision, shrunk, 0.0F) != Vec2{0.0F};
}

// Twice the signed area of an outline: positive when it is counter-clockwise.
f32 windingOf(const TileOutline& outline) {
    f32 area = 0.0F;
    for (u32 i = 0; i < outline.count; ++i) {
        const Vec2 a = outline.corners[i];
        const Vec2 b = outline.corners[(i + 1) % outline.count];
        area += (a.x * b.y) - (b.x * a.y);
    }
    return area;
}

bool hasCorner(const TileOutline& outline, Vec2 corner) {
    return std::find(outline.corners.begin(), outline.corners.begin() + outline.count, corner) !=
           outline.corners.begin() + outline.count;
}

} // namespace

TEST_CASE("Tile shapes: names, and the flips turn every shape", "[scene][collision][shapes]") {
    for (const TileShape shape :
         {TileShape::Full, TileShape::HalfBottom, TileShape::HalfTop, TileShape::HalfLeft,
          TileShape::HalfRight, TileShape::Slope, TileShape::SlopeLow, TileShape::SlopeHigh}) {
        CHECK(tileShapeNamed(tileShapeName(shape)) == shape);
        for (TileId flags = 0; flags < 8; ++flags) {
            // Every flip keeps the outline counter-clockwise, so the sweep's normals point out of it.
            const TileOutline outline = tileOutline(shape, 1U | (flags << 29U));
            CHECK(windingOf(outline) > 0.0F);
        }
    }
    CHECK_FALSE(tileShapeNamed("ramp"));
    // A slope rising to the right, mirrored, rises to the left; mirrored top to bottom it is a ceiling.
    CHECK(hasCorner(tileOutline(TileShape::Slope, 1), {1.0F, 1.0F}));
    CHECK(hasCorner(tileOutline(TileShape::Slope, 1 | kTileFlipX), {0.0F, 1.0F}));
    CHECK_FALSE(hasCorner(tileOutline(TileShape::Slope, 1 | kTileFlipX), {1.0F, 1.0F}));
    const TileOutline ceiling = tileOutline(TileShape::Slope, 1 | kTileFlipY);
    CHECK(hasCorner(ceiling, {0.0F, 1.0F}));
    CHECK(hasCorner(ceiling, {1.0F, 1.0F}));
    CHECK(hasCorner(ceiling, {1.0F, 0.0F}));
    // The diagonal turns the lower half into the right one; a quarter turn clockwise into the left one.
    CHECK(hasCorner(tileOutline(TileShape::HalfBottom, 1 | kTileFlipDiagonal), {0.5F, 1.0F}));
    CHECK(hasCorner(tileOutline(TileShape::HalfBottom, 1 | kTileFlipDiagonal | kTileFlipX), {0.5F, 0.0F}));
    CHECK(hasCorner(tileOutline(TileShape::HalfBottom, 1 | kTileFlipDiagonal | kTileFlipX), {0.0F, 1.0F}));
}

TEST_CASE("Tile shapes: a box walks up a hill of slopes and down the other side",
          "[scene][collision][shapes]") {
    // Up 45 degrees from x = 2 to a top at y = 2 over x = [4, 5), then down 45 degrees to the floor at x = 7.
    Level level;
    level.layer().setTile({2, 0}, kSlope);
    level.layer().setTile({3, 0}, kFull);
    level.layer().setTile({3, 1}, kSlope);
    for (i32 y = 0; y < 2; ++y) {
        level.layer().setTile({4, y}, kFull);
    }
    level.layer().setTile({5, 0}, kFull);
    level.layer().setTile({5, 1}, kSlope | kTileFlipX);
    level.layer().setTile({6, 0}, kSlope | kTileFlipX);
    const TilemapQuery query = level.query();
    for (const f32 speed : {0.05F, 0.3F, 1.0F}) {
        CAPTURE(speed);
        Aabb box = boxAt(0.0F, 0.0F);
        f32 highest = 0.0F;
        bool upSlope = false;
        bool downSlope = false;
        for (int frame = 0; frame < 300 && box.min.x < 9.0F; ++frame) {
            const MoveResult result = moveAgainstTiles(query, level.layer(), collision, box, {speed, -0.2F});
            shift(box, result.moved);
            CHECK_FALSE(result.hitX);
            CHECK(result.grounded); // never in the air
            CHECK_FALSE(inside(level, box));
            highest = std::max(highest, box.min.y);
            upSlope = upSlope || result.groundNormal.x < -0.7F;
            downSlope = downSlope || result.groundNormal.x > 0.7F;
            // On the slopes the box stands on them: its bottom is as high as the slope under its corner.
            if (box.max.x > 2.0F && box.max.x < 4.0F) {
                CHECK(box.min.y == Approx(box.max.x - 2.0F).margin(1e-3));
            }
            if (box.min.x > 5.0F && box.min.x < 7.0F) {
                CHECK(box.min.y == Approx(7.0F - box.min.x).margin(1e-3));
            }
        }
        CHECK(box.min.x >= 9.0F);
        CHECK(highest == Approx(2.0F).margin(1e-3));
        CHECK(box.min.y == Approx(0.0F).margin(1e-3));
        CHECK(upSlope);
        CHECK(downSlope);
    }
    // Faster than the far side is long, the box leaves the top and lands on the floor beyond, never inside.
    Aabb fast = boxAt(0.0F, 0.0F);
    for (int frame = 0; frame < 12; ++frame) {
        const MoveResult result = moveAgainstTiles(query, level.layer(), collision, fast, {2.5F, -0.2F});
        shift(fast, result.moved);
        CHECK_FALSE(inside(level, fast));
    }
    CHECK(fast.min.y == Approx(0.0F).margin(1e-3));
}

TEST_CASE("Tile shapes: gentle slopes of two tiles, walked from both sides", "[scene][collision][shapes]") {
    // Up half a tile per tile from x = 2 to a floor at y = 1 from x = 4.
    Level level;
    level.layer().setTile({2, 0}, kSlopeLow);
    level.layer().setTile({3, 0}, kSlopeHigh);
    for (i32 x = 4; x < 20; ++x) {
        level.layer().setTile({x, 0}, kFull);
    }
    const TilemapQuery query = level.query();
    Aabb box = boxAt(0.0F, 0.0F);
    for (int frame = 0; frame < 30; ++frame) {
        const MoveResult result = moveAgainstTiles(query, level.layer(), collision, box, {0.2F, -0.1F});
        shift(box, result.moved);
        CHECK_FALSE(result.hitX);
        CHECK_FALSE(inside(level, box));
        if (box.max.x > 2.01F && box.max.x < 3.99F) {
            CHECK(box.min.y == Approx((box.max.x - 2.0F) * 0.5F).margin(1e-3));
            CHECK(result.groundNormal.y == Approx(2.0F / std::sqrt(5.0F)).margin(1e-3));
        }
    }
    CHECK(box.min.y == Approx(1.0F).margin(1e-3));
    // And back down from the right.
    for (int frame = 0; frame < 60; ++frame) {
        const MoveResult result = moveAgainstTiles(query, level.layer(), collision, box, {-0.2F, -0.1F});
        shift(box, result.moved);
        CHECK(result.grounded);
        CHECK_FALSE(inside(level, box));
    }
    CHECK(box.min.y == Approx(0.0F).margin(1e-3));
}

TEST_CASE("Tile shapes: steep faces and steps stop a walking box", "[scene][collision][shapes]") {
    Level level;
    // The upper half of a gentle slope without its lower half: a step of half a tile.
    level.layer().setTile({3, 0}, kSlopeHigh);
    // A gentle slope turned over its diagonal: steeper than 45 degrees.
    level.layer().setTile({-3, 0}, kSlopeLow | kTileFlipDiagonal | kTileFlipX);
    const TilemapQuery query = level.query();
    const MoveResult step =
        moveAgainstTiles(query, level.layer(), collision, boxAt(1.0F, 0.0F), {3.0F, -0.1F});
    CHECK(step.hitX);
    CHECK(step.moved.x == Approx(3.0F - 1.4F));
    CHECK(step.moved.y == Approx(0.0F).margin(1e-4));
    CHECK(step.grounded);
    const MoveResult steep =
        moveAgainstTiles(query, level.layer(), collision, boxAt(0.0F, 0.0F), {-5.0F, -0.1F});
    CHECK(steep.hitX);
    CHECK(steep.moved.y == Approx(0.0F).margin(1e-4));
    // Falling onto the steep face: grounded, with a normal too steep to walk on.
    const MoveResult onSteep =
        moveAgainstTiles(query, level.layer(), collision, boxAt(-2.8F, 3.0F, 0.2F), {0.0F, -5.0F});
    CHECK(onSteep.grounded);
    CHECK(onSteep.groundNormal.y > 0.0F);
    CHECK(onSteep.groundNormal.y < 0.7F);
}

TEST_CASE("Tile shapes: half tiles", "[scene][collision][shapes]") {
    Level level;
    level.layer().setTile({0, 0}, kHalfBottom);
    level.layer().setTile({3, 0}, kHalfTop);
    level.layer().setTile({6, 0}, kHalfBottom | kTileFlipDiagonal); // the right half
    const TilemapQuery query = level.query();
    // Falling onto the lower half lands at half a tile.
    const MoveResult landed =
        moveAgainstTiles(query, level.layer(), collision, boxAt(0.5F, 3.0F, 0.4F), {0.0F, -5.0F});
    CHECK(landed.grounded);
    CHECK(landed.groundNormal == Vec2{0.0F, 1.0F});
    CHECK(landed.moved.y == Approx(-2.5F));
    // A small box walks under the upper half; a tall one stops at it.
    const MoveResult under =
        moveAgainstTiles(query, level.layer(), collision, boxAt(2.0F, 0.0F, 0.4F), {2.0F, -0.1F});
    CHECK_FALSE(under.hitX);
    const MoveResult tall =
        moveAgainstTiles(query, level.layer(), collision, boxAt(2.0F, 0.0F, 0.8F), {2.0F, -0.1F});
    CHECK(tall.hitX);
    CHECK(tall.moved.x == Approx(3.0F - 2.4F));
    // The right half stops a box half a tile in.
    const MoveResult right =
        moveAgainstTiles(query, level.layer(), collision, boxAt(5.0F, 0.0F), {2.0F, -0.1F});
    CHECK(right.hitX);
    CHECK(right.moved.x == Approx(6.5F - 5.4F));
}

TEST_CASE("Tile shapes: one-way tiles are passed from below and the sides and stood on from above",
          "[scene][collision][shapes]") {
    Level level;
    for (i32 x = 0; x < 4; ++x) {
        level.layer().setTile({x, 3}, kOneWay);
    }
    level.layer().setTile({8, 0}, kOneWaySlope);
    const TilemapQuery query = level.query();
    // Jumping up through the platform from the floor.
    Aabb box = boxAt(1.5F, 0.0F);
    const MoveResult jump = moveAgainstTiles(query, level.layer(), collision, box, {0.0F, 5.0F});
    CHECK_FALSE(jump.hitY);
    shift(box, jump.moved);
    // Falling back onto its top.
    const MoveResult land = moveAgainstTiles(query, level.layer(), collision, box, {0.3F, -3.0F});
    CHECK(land.grounded);
    shift(box, land.moved);
    CHECK(box.min.y == Approx(4.0F));
    // Standing on it, it walks along it and stays up.
    const MoveResult walk = moveAgainstTiles(query, level.layer(), collision, box, {1.0F, -0.2F});
    CHECK(walk.grounded);
    CHECK(walk.moved.y == Approx(0.0F).margin(1e-4));
    // A box that is partly inside the platform falls through it.
    const MoveResult through =
        moveAgainstTiles(query, level.layer(), collision, boxAt(1.5F, 3.5F), {0.0F, -2.0F});
    CHECK_FALSE(through.hitY);
    // Walking at the platform's height into it from the side does not stop.
    const MoveResult side =
        moveAgainstTiles(query, level.layer(), collision, boxAt(-1.0F, 3.1F, 0.6F), {3.0F, 0.0F});
    CHECK_FALSE(side.hitX);
    // A one-way slope is walked up from the floor, and a box under it passes up through it.
    Aabb climber = boxAt(6.0F, 0.0F);
    for (int frame = 0; frame < 20; ++frame) {
        const MoveResult result = moveAgainstTiles(query, level.layer(), collision, climber, {0.1F, -0.1F});
        shift(climber, result.moved);
    }
    CHECK(climber.min.y == Approx(climber.max.x - 8.0F).margin(1e-3));
    CHECK_FALSE(
        moveAgainstTiles(query, level.layer(), collision, boxAt(8.7F, 0.0F, 0.2F), {0.0F, 2.0F}).hitY);
    // Pushing out never counts one-way tiles.
    CHECK(pushOutOfTiles(query, level.layer(), collision, boxAt(1.5F, 3.5F), 2.0F) == Vec2{0.0F});
}

TEST_CASE("Tile shapes: a box comes out of a half tile at its middle", "[scene][collision][shapes]") {
    Level level;
    level.layer().setTile({0, 0}, kHalfBottom);
    const TilemapQuery query = level.query();
    // Stands for "no way out": no check expects it.
    constexpr f32 kNoWay = 99.0F;
    const Vec2 out =
        pushOutOfTiles(query, level.layer(), collision, boxAt(0.5F, 0.3F, 0.6F), 2.0F).value_or(Vec2{kNoWay});
    CHECK(out.x == 0.0F);
    CHECK(out.y == Approx(0.2F).margin(1e-3));
    // With a bool callback the tile is whole, as before shapes.
    const auto solid = [](TileId tile) { return tile != kNoTile; };
    const Vec2 whole =
        pushOutOfTiles(query, level.layer(), solid, boxAt(0.5F, 0.3F, 0.6F), 2.0F).value_or(Vec2{kNoWay});
    CHECK(whole.x == 0.0F);
    CHECK(whole.y == Approx(0.7F).margin(1e-3));
}

TEST_CASE("Tile shapes: moving on slopes allocates nothing", "[scene][collision][shapes][allocation]") {
    Level level;
    level.layer().setTile({2, 0}, kSlope);
    const TilemapQuery query = level.query();
    const test::AllocationCounter counter;
    const MoveResult result =
        moveAgainstTiles(query, level.layer(), collision, boxAt(1.5F, 0.0F), {1.0F, -0.1F});
    const u64 allocations = counter.count();
    CHECK(result.grounded);
    CHECK(allocations == 0);
}
