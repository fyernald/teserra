// Sets of cells (#1033): the neighbors of a cell, the bounds of a layer, the cells on a line and the ones
// connected to a cell, in every grid.

#include <teserra/scene/tile_regions.hpp>

#include <teserra/core/random.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <set>
#include <utility>
#include <vector>

using namespace teserra;
using namespace teserra::scene;

namespace {

// One map of each grid: squares, diamonds, and both staggered ones moved every way.
std::vector<Tilemap> everyGrid() {
    std::vector<Tilemap> maps{
        Tilemap{}, Tilemap{.tileSize = {2.0F, 1.0F}, .grid = {.orientation = TileOrientation::Isometric}}};
    for (const TileOrientation orientation : {TileOrientation::Staggered, TileOrientation::Hexagonal}) {
        for (const StaggerAxis axis : {StaggerAxis::X, StaggerAxis::Y}) {
            for (const StaggerIndex index : {StaggerIndex::Odd, StaggerIndex::Even}) {
                const bool hexagons = orientation == TileOrientation::Hexagonal;
                maps.push_back(Tilemap{.tileSize = {2.0F, 1.5F},
                                       .grid = {.orientation = orientation,
                                                .staggerAxis = axis,
                                                .staggerIndex = index,
                                                .hexSideLength = hexagons ? 0.75F : 0.0F}});
            }
        }
    }
    return maps;
}

bool areNeighbors(const TileGrid& grid, IVec2 a, IVec2 b) {
    const TileNeighbors neighbors = tileNeighbors(grid, a);
    return std::ranges::find(neighbors, b) != neighbors.end();
}

std::set<std::pair<i32, i32>> asSet(const std::vector<IVec2>& cells) {
    std::set<std::pair<i32, i32>> set;
    for (const IVec2 cell : cells) {
        set.emplace(cell.x, cell.y);
    }
    return set;
}

} // namespace

TEST_CASE("Tile regions: neighbors share a side, in every grid", "[scene][tilemap][tile_regions]") {
    for (const Tilemap& map : everyGrid()) {
        const usize sides = map.grid.orientation == TileOrientation::Hexagonal ? 6 : 4;
        for (const IVec2 cell : {IVec2{0, 0}, IVec2{3, 5}, IVec2{-4, -7}, IVec2{-1, 2}}) {
            const TileNeighbors neighbors = tileNeighbors(map.grid, cell);
            CAPTURE(static_cast<int>(map.grid.orientation), static_cast<int>(map.grid.staggerAxis),
                    static_cast<int>(map.grid.staggerIndex), cell.x, cell.y);
            REQUIRE(static_cast<usize>(neighbors.end() - neighbors.begin()) == sides);
            CHECK(asSet({neighbors.begin(), neighbors.end()}).size() == sides);
            for (const IVec2 neighbor : neighbors) {
                CHECK(neighbor != cell);
                CHECK(areNeighbors(map.grid, neighbor, cell));
                // Half way between the centers is the side they share: a little to either end is one of them.
                const Vec2 from = map.tileCenter(cell);
                const Vec2 way = map.tileCenter(neighbor) - from;
                CHECK(map.tileCoordAt(from + way * 0.49F) == cell);
                CHECK(map.tileCoordAt(from + way * 0.51F) == neighbor);
            }
        }
    }
}

TEST_CASE("Tile regions: the bounds of a layer hold its tiles and no more",
          "[scene][tilemap][tile_regions]") {
    TilemapLayer layer("ground");
    CHECK_FALSE(tileBounds(layer).has_value());
    layer.setTile({-40, 7}, 1);
    CHECK(tileBounds(layer) == TileRect{.min = {-40, 7}, .max = {-40, 7}});
    layer.setTile({33, -2}, 2);
    CHECK(tileBounds(layer) == TileRect{.min = {-40, -2}, .max = {33, 7}});
    layer.setTile({-40, 7}, kNoTile); // its chunk stays, without a tile
    CHECK(tileBounds(layer) == TileRect{.min = {33, -2}, .max = {33, -2}});

    CHECK(TileRect::between({3, -1}, {-2, 4}) == TileRect{.min = {-2, -1}, .max = {3, 4}});
    CHECK(TileRect::between({3, -1}, {-2, 4}).contains({3, 4}));
    CHECK_FALSE(TileRect{}.contains({0, 0}));
}

TEST_CASE("Tile regions: a line has both its ends and no gap, in every grid",
          "[scene][tilemap][tile_regions]") {
    CHECK(tilesOnLine(Tilemap{}, {0, 0}, {4, 2}) ==
          std::vector<IVec2>{{0, 0}, {1, 1}, {2, 1}, {3, 2}, {4, 2}});
    CHECK(tilesOnLine(Tilemap{}, {2, 2}, {2, 2}) == std::vector<IVec2>{{2, 2}});

    Random random{33};
    for (const Tilemap& map : everyGrid()) {
        const bool staggered = map.grid.orientation == TileOrientation::Staggered ||
                               map.grid.orientation == TileOrientation::Hexagonal;
        for (int line = 0; line < 200; ++line) {
            const IVec2 from{random.range(-20, 20), random.range(-20, 20)};
            const IVec2 to{random.range(-20, 20), random.range(-20, 20)};
            const std::vector<IVec2> cells = tilesOnLine(map, from, to);
            CAPTURE(static_cast<int>(map.grid.orientation), static_cast<int>(map.grid.staggerAxis),
                    static_cast<int>(map.grid.staggerIndex), from.x, from.y, to.x, to.y);
            REQUIRE(!cells.empty());
            CHECK(cells.front() == from);
            CHECK(cells.back() == to);
            CHECK(asSet(cells).size() == cells.size());
            bool touching = true;
            for (usize index = 1; index < cells.size(); ++index) {
                // Through a side, or through a corner, which two neighbors have a neighbor in common for.
                const TileNeighbors round = tileNeighbors(map.grid, cells[index]);
                touching = touching && (areNeighbors(map.grid, cells[index - 1], cells[index]) ||
                                        std::ranges::any_of(round, [&](IVec2 cell) {
                                            return areNeighbors(map.grid, cells[index - 1], cell);
                                        }));
            }
            CHECK(touching);
            if (!staggered) {
                CHECK(cells.size() ==
                      static_cast<usize>(std::max(std::abs(to.x - from.x), std::abs(to.y - from.y))) + 1);
            }
        }
    }
}

TEST_CASE("Tile regions: the connected cells stop at others and at the bounds",
          "[scene][tilemap][tile_regions]") {
    // A room of 5 x 4 with a wall that leaves a gap only through a corner.
    Tilemap map;
    TilemapLayer& layer = map.addLayer("walls");
    for (const IVec2 wall : {IVec2{2, 0}, IVec2{2, 1}, IVec2{3, 2}, IVec2{3, 3}}) {
        layer.setTile(wall, 1);
    }
    const TileRect room{.min = {0, 0}, .max = {4, 3}};
    int asked = 0;
    const auto open = [&](IVec2 cell) {
        ++asked;
        return layer.tile(cell) == kNoTile;
    };
    const std::vector<IVec2> left = connectedTiles(map, {0, 0}, room, open);
    CHECK(left.size() == 10); // 2 x 4 and the two above the wall, not through the corner to the right
    CHECK(left.front() == IVec2{0, 0});
    CHECK(asSet(left).size() == left.size());
    CHECK(asked <= 20); // each cell once
    CHECK(connectedTiles(map, {4, 0}, room, open).size() == 6);
    CHECK(connectedTiles(map, {2, 0}, room, open).empty());
    CHECK(connectedTiles(map, {5, 0}, room, open).empty());

    // Every cell of an open area is connected, in every grid.
    for (const Tilemap& grid : everyGrid()) {
        const TileRect area{.min = {-3, -5}, .max = {4, 2}};
        CHECK(connectedTiles(grid, {0, 0}, area, [](IVec2) { return true; }).size() == 64);
    }
}
