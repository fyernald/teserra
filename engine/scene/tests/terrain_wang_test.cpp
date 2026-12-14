// Tiled Wang sets as terrains (#729): the rule an artist made becomes a Terrain with global tile ids.

#include <teserra/scene/terrain_wang.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <array>
#include <string>

using namespace teserra;
using namespace teserra::scene;
using Catch::Matchers::ContainsSubstring;

namespace {

// The position of each neighbor bit in a wangid: top, top right, right, bottom right, bottom, bottom left,
// left, top left.
constexpr std::array<u8, 8> kBits{neighbor::kNorth,     neighbor::kNorthEast, neighbor::kEast,
                                  neighbor::kSouthEast, neighbor::kSouth,     neighbor::kSouthWest,
                                  neighbor::kWest,      neighbor::kNorthWest};

assets::TiledWangTile tileFor(u32 id, u8 mask, u8 color) {
    assets::TiledWangTile tile;
    tile.tileId = id;
    for (usize position = 0; position < 8; ++position) {
        tile.wangId[position] = (mask & kBits[position]) != 0U ? color : u8{0};
    }
    return tile;
}

// A mixed set with one tile for every blob mask, tile ids 0 to 46 in the order of blobMasks().
assets::TiledWangSet blobSet() {
    assets::TiledWangSet set;
    set.name = "ground";
    set.type = "mixed";
    set.colorCount = 1;
    const auto& masks = blobMasks();
    for (usize index = 0; index < masks.size(); ++index) {
        set.tiles.push_back(tileFor(static_cast<u32>(index), masks[index], 1));
    }
    return set;
}

// An edge set with one tile for each of the 16 combinations of the sides, tile id = the four-bit index.
assets::TiledWangSet edgeSet() {
    assets::TiledWangSet set;
    set.name = "walls";
    set.type = "edge";
    set.colorCount = 1;
    for (u32 index = 0; index < 16; ++index) {
        u8 mask = 0;
        mask |= (index & 1U) != 0U ? neighbor::kNorth : u8{0};
        mask |= (index & 2U) != 0U ? neighbor::kEast : u8{0};
        mask |= (index & 4U) != 0U ? neighbor::kSouth : u8{0};
        mask |= (index & 8U) != 0U ? neighbor::kWest : u8{0};
        set.tiles.push_back(tileFor(index, mask, 1));
    }
    return set;
}

assets::TiledTileset tilesetOf(u32 firstGid) {
    assets::TiledTileset tileset;
    tileset.name = "grass";
    tileset.firstGid = firstGid;
    tileset.tileCount = 64;
    return tileset;
}

} // namespace

TEST_CASE("terrainFromWangSet: a mixed set becomes a blob terrain with global tile ids",
          "[scene][terrain][tiled]") {
    const Result<Terrain> terrain = terrainFromWangSet(tilesetOf(101), blobSet());
    REQUIRE(terrain.has_value());
    CHECK(terrain->isBlob());
    CHECK(terrain->tileFor(0) == 101);   // the lone cell: tile 0
    CHECK(terrain->tileFor(255) == 147); // surrounded: tile 46
    CHECK(terrain->tileFor(neighbor::kNorth | neighbor::kEast) ==
          terrain->tileFor(neighbor::kNorth | neighbor::kEast | neighbor::kSouthWest));

    // Painted on a layer, it places what the artist drew: a 3x3 block has a middle that is the surrounded
    // tile.
    TilemapLayer layer{"ground"};
    for (i32 y = 0; y < 3; ++y) {
        for (i32 x = 0; x < 3; ++x) {
            paintTerrain(layer, *terrain, {x, y});
        }
    }
    CHECK(layer.tile({1, 1}) == 147);
    CHECK(layer.tile({0, 0}) == terrain->tileFor(neighbor::kNorth | neighbor::kNorthEast | neighbor::kEast));
}

TEST_CASE("terrainFromWangSet: an edge set becomes an edges terrain", "[scene][terrain][tiled]") {
    const Result<Terrain> terrain = terrainFromWangSet(tilesetOf(1), edgeSet());
    REQUIRE(terrain.has_value());
    CHECK_FALSE(terrain->isBlob());
    CHECK(terrain->tileFor(0) == 1);
    CHECK(terrain->tileFor(neighbor::kNorth | neighbor::kSouth) == 6); // index 1 + 4 = 5, gid 1 + 5
    TilemapLayer layer{"walls"};
    paintTerrain(layer, *terrain, {0, 0});
    paintTerrain(layer, *terrain, {1, 0});
    CHECK(layer.tile({0, 0}) == 1 + 2); // a neighbor to the east: index 2
    CHECK(layer.tile({1, 0}) == 1 + 8); // a neighbor to the west: index 8
}

TEST_CASE("terrainFromWangSet: a second color is its own terrain, and tiles of other colors are left out",
          "[scene][terrain][tiled]") {
    assets::TiledWangSet set = edgeSet();
    set.colorCount = 2;
    for (u32 index = 0; index < 16; ++index) {
        u8 mask = 0;
        mask |= (index & 1U) != 0U ? neighbor::kNorth : u8{0};
        mask |= (index & 2U) != 0U ? neighbor::kEast : u8{0};
        mask |= (index & 4U) != 0U ? neighbor::kSouth : u8{0};
        mask |= (index & 8U) != 0U ? neighbor::kWest : u8{0};
        set.tiles.push_back(tileFor(100 + index, mask, 2)); // the same shapes for color 2, ids 100 to 115
    }
    set.tiles.push_back(tileFor(200, neighbor::kNorth, 1));
    set.tiles.back().wangId[2] = 2; // a tile with both colors: part of neither terrain
    const assets::TiledTileset tileset = tilesetOf(1);
    const Result<Terrain> first = terrainFromWangSet(tileset, set, 1);
    const Result<Terrain> second = terrainFromWangSet(tileset, set, 2);
    REQUIRE(first.has_value());
    REQUIRE(second.has_value());
    CHECK(first->tileFor(0) == 1); // the empty tile (no color anywhere) is the same for both
    CHECK(second->tileFor(0) == 1);
    CHECK(first->tileFor(neighbor::kNorth) == 2);    // tile 1 of color 1
    CHECK(second->tileFor(neighbor::kNorth) == 102); // tile 101 of color 2
    CHECK_FALSE(first->contains(201));
    CHECK_FALSE(second->contains(201));
}

TEST_CASE(
    "terrainFromWangSet: a corner set, a color the set lacks and a missing tile are errors that say why",
    "[scene][terrain][tiled]") {
    const auto message = [](const Result<Terrain>& result) {
        return result ? std::string{} : result.error().message;
    };
    assets::TiledWangSet corner = edgeSet();
    corner.type = "corner";
    CHECK_THAT(message(terrainFromWangSet(tilesetOf(1), corner)),
               ContainsSubstring("corner sets are not supported"));
    CHECK_THAT(message(terrainFromWangSet(tilesetOf(1), edgeSet(), 2)),
               ContainsSubstring("1 colors, not a color 2"));
    CHECK_THAT(message(terrainFromWangSet(tilesetOf(1), edgeSet(), 0)), ContainsSubstring("not a color 0"));
    // Take the tile that has all four sides out of the edge set: the error names the missing combination.
    assets::TiledWangSet gap = edgeSet();
    gap.tiles.pop_back();
    const std::string missing = message(terrainFromWangSet(tilesetOf(1), gap));
    CHECK_THAT(missing, ContainsSubstring("Wang set 'walls' of tileset 'grass'"));
    CHECK_THAT(missing, ContainsSubstring("top, right, bottom, left"));
    assets::TiledWangSet blobGap = blobSet();
    blobGap.tiles.erase(blobGap.tiles.begin() + 10);
    CHECK_THAT(message(terrainFromWangSet(tilesetOf(1), blobGap)),
               ContainsSubstring("no tile with color 1 at"));
}
