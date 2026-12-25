// Terrains (#712): a cell takes its tile from which of its neighbors are the same terrain, so painting an
// area places edges and corners by itself, and erasing closes them again.

#include <teserra/scene/terrain.hpp>

#include <teserra/core/random.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <set>

using namespace teserra;
using namespace teserra::scene;

namespace {

// An edges terrain whose tile for mask m (the four sides, bit 0 north) is 100 + m.
Terrain edgeTerrain() {
    std::array<TileId, kEdgeTileCount> tiles{};
    for (usize index = 0; index < tiles.size(); ++index) {
        tiles[index] = static_cast<TileId>(100 + index);
    }
    return Terrain::edges(tiles);
}

// A blob terrain whose tile for the n-th canonical mask is 200 + n.
Terrain blobTerrain() {
    std::array<TileId, kBlobTileCount> tiles{};
    for (usize index = 0; index < tiles.size(); ++index) {
        tiles[index] = static_cast<TileId>(200 + index);
    }
    return Terrain::blob(tiles);
}

// A corners terrain whose tile for corner index i (bit 0 top right, 1 bottom right, 2 bottom left, 3 top
// left) is 300 + i, but none for no corner.
Terrain cornerTerrain() {
    std::array<TileId, kCornerTileCount> tiles{};
    for (usize index = 1; index < tiles.size(); ++index) {
        tiles[index] = static_cast<TileId>(300 + index);
    }
    return Terrain::corners(tiles);
}

constexpr u8 kNe = neighbor::kNorthEast;
constexpr u8 kSe = neighbor::kSouthEast;
constexpr u8 kSw = neighbor::kSouthWest;
constexpr u8 kNw = neighbor::kNorthWest;

// The tile of cornerTerrain() for the corners in `mask`.
TileId cornerTile(u8 mask) {
    const u32 index = ((mask & kNe) != 0U ? 1U : 0U) | ((mask & kSe) != 0U ? 2U : 0U) |
                      ((mask & kSw) != 0U ? 4U : 0U) | ((mask & kNw) != 0U ? 8U : 0U);
    return index == 0 ? kNoTile : static_cast<TileId>(300 + index);
}

TileId blobTile(u8 mask) {
    const auto& masks = blobMasks();
    const auto found = std::ranges::find(masks, canonicalBlobMask(mask));
    return static_cast<TileId>(200 + (found - masks.begin()));
}

} // namespace

TEST_CASE("Terrain: the blob set has 47 distinct masks and corners need both their sides",
          "[scene][terrain]") {
    const auto& masks = blobMasks();
    CHECK(std::set<u8>(masks.begin(), masks.end()).size() == kBlobTileCount);
    CHECK(std::is_sorted(masks.begin(), masks.end()));
    CHECK(masks.front() == 0);
    CHECK(masks.back() == 255);
    // A corner with only one of its sides is dropped; with both it stays.
    CHECK(canonicalBlobMask(neighbor::kNorth | neighbor::kNorthEast) == neighbor::kNorth);
    CHECK(canonicalBlobMask(neighbor::kNorth | neighbor::kEast | neighbor::kNorthEast) ==
          (neighbor::kNorth | neighbor::kEast | neighbor::kNorthEast));
    CHECK(canonicalBlobMask(neighbor::kNorthEast | neighbor::kSouthWest) == 0);
    CHECK(canonicalBlobMask(255) == 255);
}

TEST_CASE("Terrain: tileFor reads the mask, and contains knows its tiles", "[scene][terrain]") {
    const Terrain edges = edgeTerrain();
    CHECK(edges.tileFor(0) == 100);
    CHECK(edges.tileFor(neighbor::kNorth | neighbor::kSouth) == 105); // bits 0 and 2: north and south
    CHECK(edges.tileFor(neighbor::kNorth | neighbor::kEast | neighbor::kSouth | neighbor::kWest) == 115);
    CHECK(edges.tileFor(neighbor::kNorthEast | neighbor::kSouthWest) ==
          100); // corners are ignored by an edges terrain
    CHECK(edges.contains(100));
    CHECK(edges.contains(115));
    CHECK_FALSE(edges.contains(99));
    CHECK_FALSE(edges.contains(kNoTile));
    CHECK_FALSE(edges.isBlob());
    const Terrain blob = blobTerrain();
    CHECK(blob.isBlob());
    CHECK(blob.tileFor(0) == 200);
    CHECK(blob.tileFor(255) == 246);
    CHECK(blob.tileFor(neighbor::kNorth | neighbor::kNorthEast) ==
          blob.tileFor(neighbor::kNorth)); // the lone corner does not count
}

TEST_CASE(
    "paintTerrain: a line gets ends and middles, a plus its arms and center, and an erase closes the edges",
    "[scene][terrain]") {
    TilemapLayer layer{"ground"};
    const Terrain edges = edgeTerrain();
    paintTerrain(layer, edges, {0, 0});
    CHECK(layer.tile({0, 0}) == 100); // alone
    paintTerrain(layer, edges, {1, 0});
    CHECK(layer.tile({0, 0}) == 102); // a neighbor to the east: index bit 1
    CHECK(layer.tile({1, 0}) == 108); // a neighbor to the west: index bit 3
    paintTerrain(layer, edges, {2, 0});
    CHECK(layer.tile({1, 0}) == 110); // east and west: the middle of a line
    paintTerrain(layer, edges, {-1, 0});
    CHECK(layer.tile({0, 0}) == 110);
    CHECK(layer.tile({-1, 0}) == 102);

    TilemapLayer plus{"plus"};
    for (const IVec2 cell : {IVec2{0, 0}, IVec2{1, 0}, IVec2{-1, 0}, IVec2{0, 1}, IVec2{0, -1}}) {
        paintTerrain(plus, edges, cell);
    }
    CHECK(plus.tile({0, 0}) == 115);  // all four sides
    CHECK(plus.tile({0, 1}) == 104);  // the north arm: its neighbor is to the south (bit 2)
    CHECK(plus.tile({0, -1}) == 101); // the south arm: its neighbor is to the north (bit 0)
    CHECK(plus.tile({1, 0}) == 108);
    eraseTerrain(plus, edges, {0, 0});
    CHECK(plus.tile({0, 0}) == kNoTile);
    CHECK(plus.tile({0, 1}) == 100); // the arms are alone now
    CHECK(plus.tile({1, 0}) == 100);
    // Erasing a cell that is not terrain changes nothing, and painting a painted cell does not either.
    eraseTerrain(plus, edges, {5, 5});
    paintTerrain(plus, edges, {0, 1});
    CHECK(plus.tile({0, 1}) == 100);
}

TEST_CASE("paintTerrain: other tiles are neighbors that do not count, and are never replaced by retiling",
          "[scene][terrain]") {
    TilemapLayer layer{"ground"};
    const Terrain edges = edgeTerrain();
    layer.setTile({1, 0}, 9); // a rock: not a tile of the terrain
    paintTerrain(layer, edges, {0, 0});
    CHECK(layer.tile({0, 0}) == 100); // the rock is not a terrain neighbor
    CHECK(layer.tile({1, 0}) == 9);   // and was not touched
    retileTerrain(layer, edges, {1, 0});
    CHECK(layer.tile({1, 0}) == 9);
}

TEST_CASE("Terrain: every neighborhood of a blob terrain gets its canonical tile, all 47 of them",
          "[scene][terrain]") {
    const Terrain blob = blobTerrain();
    struct Offset {
        IVec2 delta;
        u8 bit;
    };
    const std::array<Offset, 8> offsets{{{{0, 1}, neighbor::kNorth},
                                         {{1, 1}, neighbor::kNorthEast},
                                         {{1, 0}, neighbor::kEast},
                                         {{1, -1}, neighbor::kSouthEast},
                                         {{0, -1}, neighbor::kSouth},
                                         {{-1, -1}, neighbor::kSouthWest},
                                         {{-1, 0}, neighbor::kWest},
                                         {{-1, 1}, neighbor::kNorthWest}}};
    std::set<TileId> seen;
    for (u32 mask = 0; mask < 256U; ++mask) {
        TilemapLayer layer{"blob"};
        const IVec2 center{-40, 70}; // negative and positive coordinates, away from a chunk's corner
        layer.setTile(center, blob.tileFor(0));
        for (const Offset& offset : offsets) {
            if ((mask & offset.bit) != 0U) {
                layer.setTile(center + offset.delta, blob.tileFor(0));
            }
        }
        CHECK(terrainNeighbors(layer, blob, center) == mask);
        retileTerrain(layer, blob, center);
        CHECK(layer.tile(center) == blobTile(static_cast<u8>(mask)));
        seen.insert(layer.tile(center));
    }
    CHECK(seen.size() == kBlobTileCount);
}

TEST_CASE("paintTerrain: a filled block of a blob terrain has corners, edges and a middle; an L keeps its "
          "inner corner out",
          "[scene][terrain]") {
    TilemapLayer layer{"blob"};
    const Terrain blob = blobTerrain();
    for (i32 y = 0; y < 3; ++y) {
        for (i32 x = 0; x < 3; ++x) {
            paintTerrain(layer, blob, {x, y});
        }
    }
    CHECK(layer.tile({1, 1}) == blobTile(255)); // the middle: surrounded
    CHECK(layer.tile({0, 0}) ==
          blobTile(neighbor::kNorth | neighbor::kNorthEast | neighbor::kEast)); // bottom left corner
    CHECK(layer.tile({2, 2}) ==
          blobTile(neighbor::kSouth | neighbor::kSouthWest | neighbor::kWest)); // top right corner
    CHECK(layer.tile({1, 0}) == blobTile(neighbor::kWest | neighbor::kNorthWest | neighbor::kNorth |
                                         neighbor::kNorthEast | neighbor::kEast)); // bottom edge
    CHECK(layer.tile({0, 1}) == blobTile(neighbor::kNorth | neighbor::kNorthEast | neighbor::kEast |
                                         neighbor::kSouthEast | neighbor::kSouth)); // left edge
    // Taking the middle out leaves a ring whose inner corners are the missing neighbors.
    eraseTerrain(layer, blob, {1, 1});
    CHECK(layer.tile({1, 1}) == kNoTile);
    CHECK(layer.tile({0, 0}) ==
          blobTile(neighbor::kNorth |
                   neighbor::kEast)); // the diagonal cell is there but the sides lead to a hole
    CHECK(layer.tile({1, 0}) == blobTile(neighbor::kWest | neighbor::kEast));
    // An L: the corner cell has two sides and no diagonal.
    TilemapLayer shape{"l"};
    for (const IVec2 cell : {IVec2{0, 0}, IVec2{1, 0}, IVec2{0, 1}}) {
        paintTerrain(shape, blob, cell);
    }
    CHECK(shape.tile({0, 0}) ==
          blobTile(neighbor::kNorth | neighbor::kEast)); // no north east: (1, 1) is empty
}

TEST_CASE("retileTerrainArea: tiles set in bulk are retiled in one pass", "[scene][terrain]") {
    TilemapLayer layer{"ground"};
    const Terrain edges = edgeTerrain();
    for (i32 x = 0; x < 4; ++x) {
        layer.setTile({x, 0}, edges.tileFor(0)); // a row of terrain tiles, all lone
    }
    retileTerrainArea(layer, edges, {0, 0}, {3, 0});
    CHECK(layer.tile({0, 0}) == 102);
    CHECK(layer.tile({1, 0}) == 110);
    CHECK(layer.tile({2, 0}) == 110);
    CHECK(layer.tile({3, 0}) == 108);
}

TEST_CASE("Terrain: a corners terrain picks a tile by the four corners and knows each tile's corners",
          "[scene][terrain]") {
    const Terrain corners = cornerTerrain();
    CHECK(corners.kind() == TerrainKind::Corners);
    CHECK_FALSE(corners.isBlob());
    CHECK(edgeTerrain().kind() == TerrainKind::Edges);
    CHECK(blobTerrain().kind() == TerrainKind::Blob);
    CHECK(corners.tileFor(0) == kNoTile);
    CHECK(corners.tileFor(kNe) == 301);
    CHECK(corners.tileFor(kNe | kSe | kSw | kNw) == 315);
    // The sides do not count.
    CHECK(corners.tileFor(neighbor::kNorth | neighbor::kEast | kSw) == 304);
    for (u32 mask = 0; mask < 256U; ++mask) {
        const u8 cornerMask = static_cast<u8>(mask) & (kNe | kSe | kSw | kNw);
        CHECK(corners.cornersOf(corners.tileFor(static_cast<u8>(mask))) == cornerMask);
    }
    CHECK_FALSE(corners.contains(kNoTile));
    CHECK(corners.contains(308));
    CHECK(corners.cornersOf(9) == 0);         // not one of its tiles
    CHECK(edgeTerrain().cornersOf(105) == 0); // another kind of terrain has no corners
}

TEST_CASE("paintTerrain: a cell of a corners terrain is whole, and its neighbors take the corners they share",
          "[scene][terrain]") {
    TilemapLayer layer{"ground"};
    const Terrain corners = cornerTerrain();
    paintTerrain(layer, corners, {0, 0});
    CHECK(layer.tile({0, 0}) == cornerTile(kNe | kSe | kSw | kNw));
    // y is up: the cell above shares its two bottom corners, the one to the right its two left ones.
    CHECK(layer.tile({0, 1}) == cornerTile(kSe | kSw));
    CHECK(layer.tile({0, -1}) == cornerTile(kNe | kNw));
    CHECK(layer.tile({1, 0}) == cornerTile(kSw | kNw));
    CHECK(layer.tile({-1, 0}) == cornerTile(kNe | kSe));
    CHECK(layer.tile({1, 1}) == cornerTile(kSw));
    CHECK(layer.tile({-1, 1}) == cornerTile(kSe));
    CHECK(layer.tile({-1, -1}) == cornerTile(kNe));
    CHECK(layer.tile({1, -1}) == cornerTile(kNw));
    CHECK(layer.tile({2, 0}) == kNoTile);
    CHECK(terrainCorners(layer, corners, {1, 1}) == kSw);

    // A 3 x 3 area: every cell of it is whole, and erasing the middle leaves a hole whose sides keep their
    // outer corners.
    TilemapLayer area{"area"};
    for (i32 y = 0; y < 3; ++y) {
        for (i32 x = 0; x < 3; ++x) {
            paintTerrain(area, corners, {x, y});
        }
    }
    for (i32 y = 0; y < 3; ++y) {
        for (i32 x = 0; x < 3; ++x) {
            CHECK(area.tile({x, y}) == cornerTile(kNe | kSe | kSw | kNw));
        }
    }
    CHECK(area.tile({1, 3}) == cornerTile(kSe | kSw));
    CHECK(area.tile({3, 3}) == cornerTile(kSw));
    eraseTerrain(area, corners, {1, 1});
    CHECK(area.tile({1, 1}) == kNoTile);
    CHECK(area.tile({1, 2}) == cornerTile(kNe | kNw));
    CHECK(area.tile({0, 1}) == cornerTile(kSw | kNw));
    CHECK(area.tile({2, 2}) == cornerTile(kNe | kSe | kNw));
    CHECK(area.tile({0, 0}) == cornerTile(kSe | kSw | kNw));
}

TEST_CASE("paintTerrainCorner: a corner shared by four cells, and other tiles round it are kept",
          "[scene][terrain]") {
    TilemapLayer layer{"ground"};
    const Terrain corners = cornerTerrain();
    layer.setTile({-1, -1}, 9); // a rock below and to the left of the corner (0, 0)
    paintTerrainCorner(layer, corners, {0, 0});
    CHECK(layer.tile({0, 0}) == cornerTile(kSw));
    CHECK(layer.tile({-1, 0}) == cornerTile(kSe));
    CHECK(layer.tile({0, -1}) == cornerTile(kNw));
    CHECK(layer.tile({-1, -1}) == 9);
    paintTerrainCorner(layer, corners, {1, 0});
    CHECK(layer.tile({0, 0}) == cornerTile(kSw | kSe));
    eraseTerrainCorner(layer, corners, {0, 0});
    CHECK(layer.tile({0, 0}) == cornerTile(kSe));
    CHECK(layer.tile({-1, 0}) == kNoTile);
    CHECK(layer.tile({-1, -1}) == 9);
    // Painting over the rock replaces it, as for the other kinds of terrain.
    paintTerrain(layer, corners, {-1, -1});
    CHECK(layer.tile({-1, -1}) == cornerTile(kNe | kSe | kSw | kNw));
    retileTerrain(layer, corners, {5, 5}); // an empty cell with no corner round it stays empty
    CHECK(layer.tile({5, 5}) == kNoTile);
}

TEST_CASE("retileTerrainArea: whole cells of a corners terrain set in bulk give their ring its edges",
          "[scene][terrain]") {
    const Terrain corners = cornerTerrain();
    TilemapLayer painted{"painted"};
    TilemapLayer bulk{"bulk"};
    for (const IVec2 cell : {IVec2{0, 0}, IVec2{1, 0}, IVec2{1, 1}}) {
        paintTerrain(painted, corners, cell);
        bulk.setTile(cell, corners.tileFor(kNe | kSe | kSw | kNw));
    }
    retileTerrainArea(bulk, corners, {-1, -1}, {2, 2});
    for (i32 y = -1; y <= 2; ++y) {
        for (i32 x = -1; x <= 2; ++x) {
            CHECK(bulk.tile({x, y}) == painted.tile({x, y}));
        }
    }
}

TEST_CASE("paintTerrain: a corners terrain matches a grid of painted corners after random strokes",
          "[scene][terrain]") {
    // The reference keeps which corners are terrain; every cell must show exactly its four.
    constexpr i32 kSize = 8;
    const Terrain corners = cornerTerrain();
    TilemapLayer layer{"ground"};
    std::array<std::array<bool, kSize + 1>, kSize + 1> painted{};
    const auto setReference = [&](IVec2 corner, bool on) {
        painted[static_cast<usize>(corner.y)][static_cast<usize>(corner.x)] = on;
    };
    Random random{12345U};
    for (i32 stroke = 0; stroke < 400; ++stroke) {
        const bool on = random.chance(0.66F);
        if (random.chance(0.5F)) {
            const IVec2 cell{random.range(0, kSize - 1), random.range(0, kSize - 1)};
            on ? paintTerrain(layer, corners, cell) : eraseTerrain(layer, corners, cell);
            for (const IVec2 offset : {IVec2{0, 0}, IVec2{1, 0}, IVec2{0, 1}, IVec2{1, 1}}) {
                setReference(cell + offset, on);
            }
        } else {
            const IVec2 corner{random.range(0, kSize), random.range(0, kSize)};
            on ? paintTerrainCorner(layer, corners, corner) : eraseTerrainCorner(layer, corners, corner);
            setReference(corner, on);
        }
    }
    const auto at = [&](i32 x, i32 y) {
        return x >= 0 && y >= 0 && x <= kSize && y <= kSize &&
               painted[static_cast<usize>(y)][static_cast<usize>(x)];
    };
    for (i32 y = -1; y <= kSize; ++y) {
        for (i32 x = -1; x <= kSize; ++x) {
            u8 mask = 0;
            mask |= at(x, y) ? kSw : u8{0};
            mask |= at(x + 1, y) ? kSe : u8{0};
            mask |= at(x + 1, y + 1) ? kNe : u8{0};
            mask |= at(x, y + 1) ? kNw : u8{0};
            CHECK(layer.tile({x, y}) == cornerTile(mask));
            CHECK(terrainCorners(layer, corners, {x, y}) == mask);
        }
    }
}

TEST_CASE("Terrain: a tile painted over a terrain closes its edges, and whole beside a corners one",
          "[scene][terrain]") {
    const std::array terrains{edgeTerrain(), cornerTerrain()};
    TilemapLayer layer("ground");
    for (i32 x = 0; x < 3; ++x) {
        paintTile(layer, {x, 0}, TileBrush{.terrain = &terrains[0]}, terrains);
    }
    CHECK(layer.tile({1, 0}) == 100 + 0b1010); // east and west
    paintTile(layer, {1, 0}, TileBrush{.tile = 7}, terrains);
    CHECK(layer.tile({0, 0}) == 100);
    CHECK(layer.tile({1, 0}) == 7);
    CHECK(layer.tile({2, 0}) == 100);
    paintTile(layer, {1, 0}, TileBrush{.terrain = &terrains[0]}, terrains);
    CHECK(layer.tile({0, 0}) == 100 + 0b0010);
    paintTile(layer, {2, 0}, TileBrush{.tile = 100}, terrains); // one of its own, placed by hand
    CHECK(layer.tile({1, 0}) == 100 + 0b1010);
    // Without the terrain in the list its neighbors are left alone.
    paintTile(layer, {0, 0}, TileBrush{});
    CHECK(layer.tile({1, 0}) == 100 + 0b1010);

    TilemapLayer corners("corners");
    for (i32 x = 0; x < 3; ++x) {
        paintTile(corners, {x, 0}, TileBrush{.terrain = &terrains[1]}, terrains);
    }
    paintTile(corners, {1, 0}, TileBrush{.tile = 7}, terrains);
    CHECK(corners.tile({0, 0}) == cornerTile(kNe | kSe | kSw | kNw));
    paintTile(corners, {0, 0}, TileBrush{}, terrains);
    CHECK(corners.tile({0, 0}) == kNoTile);
    CHECK(corners.tile({-1, 0}) == kNoTile);
}
