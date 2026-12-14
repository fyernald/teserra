// Terrains (#712): a cell takes its tile from which of its neighbors are the same terrain, so painting an
// area places edges and corners by itself, and erasing closes them again.

#include <teserra/scene/terrain.hpp>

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
