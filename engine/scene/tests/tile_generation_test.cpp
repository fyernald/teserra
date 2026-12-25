// Maps made from rules and a seed (#1033): the same on every run and platform, land that fits together across
// areas, rooms that do not overlap and can all be reached, and layouts painted with tiles and terrains.

#include <teserra/scene/tile_generation.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <vector>

using namespace teserra;
using namespace teserra::scene;

namespace {

// Calls f(cell) for every cell of `area`.
template <typename F>
void forEachCell(const TileRect& area, F&& f) {
    for (i32 y = area.min.y; y <= area.max.y; ++y) {
        for (i32 x = area.min.x; x <= area.max.x; ++x) {
            f(IVec2{x, y});
        }
    }
}

// A number for the kinds of a layout, which changes with any of them (FNV-1a).
u64 fingerprint(const TileLayout& layout) {
    u64 hash = 0xCBF29CE484222325ULL;
    forEachCell(layout.area(), [&](IVec2 cell) { hash = (hash ^ layout.at(cell)) * 0x100000001B3ULL; });
    return hash;
}

usize countKind(const TileLayout& layout, u8 kind) {
    usize count = 0;
    forEachCell(layout.area(), [&](IVec2 cell) { count += layout.at(cell) == kind ? 1U : 0U; });
    return count;
}

// How many cells are of another kind than the one to their right.
usize borders(const TileLayout& layout) {
    usize count = 0;
    forEachCell(layout.area(), [&](IVec2 cell) {
        if (cell.x < layout.area().max.x && layout.at(cell) != layout.at(cell + IVec2{1, 0})) {
            ++count;
        }
    });
    return count;
}

} // namespace

TEST_CASE("TileLayout: a kind for each cell of an area", "[scene][tilemap][tile_generation]") {
    TileLayout layout({.min = {-2, -1}, .max = {1, 3}}, 4);
    CHECK(layout.at({-2, -1}) == 4);
    layout.set({1, 3}, 9);
    CHECK(layout.at({1, 3}) == 9);
    CHECK(countKind(layout, 4) == 19);
    CHECK(TileLayout(TileRect{}) == TileLayout(TileRect{}));
}

TEST_CASE("noiseLayout: the same rules and seed give the same land on every platform",
          "[scene][tilemap][tile_generation]") {
    const TileRect area{.min = {-30, -20}, .max = {33, 43}};
    const TileNoise rules{.size = 12, .detail = 3, .limits = {0.4F, 0.6F}};
    const TileLayout land = noiseLayout(area, rules, 33);
    CHECK(land == noiseLayout(area, rules, 33));
    CHECK_FALSE(land == noiseLayout(area, rules, 34));
    CHECK(fingerprint(land) == 0x53BB17D2A57250D4ULL);
    for (const u8 kind : {u8{0}, u8{1}, u8{2}}) {
        CHECK(countKind(land, kind) > 100);
    }

    // A part of the area made by itself is that part.
    const TileLayout part = noiseLayout({.min = {0, 0}, .max = {15, 9}}, rules, 33);
    bool same = true;
    forEachCell(part.area(), [&](IVec2 cell) { same = same && part.at(cell) == land.at(cell); });
    CHECK(same);
}

TEST_CASE("noiseLayout: half is below 0.5, and size and detail say how rough it is",
          "[scene][tilemap][tile_generation]") {
    const TileRect area{.min = {0, 0}, .max = {255, 255}};
    const usize cells = usize{256} * 256;
    const TileLayout smooth = noiseLayout(area, {.size = 16, .detail = 1}, 7);
    const usize below = countKind(smooth, 0);
    CHECK(below > cells * 45 / 100);
    CHECK(below < cells * 55 / 100);
    CHECK(borders(smooth) < borders(noiseLayout(area, {.size = 16, .detail = 4}, 7)));
    CHECK(borders(smooth) < borders(noiseLayout(area, {.size = 4, .detail = 1}, 7)));

    CHECK(countKind(noiseLayout(area, {.limits = {}}, 7), 0) == cells);
    CHECK(countKind(noiseLayout(area, {.limits = {0.0F, 1.0F}}, 7), 1) == cells);
    // More layers of detail than fit in the size add nothing.
    CHECK(noiseLayout(area, {.size = 4, .detail = 3}, 7) == noiseLayout(area, {.size = 4, .detail = 9}, 7));
}

TEST_CASE("roomLayout: rooms keep apart and every one can be reached", "[scene][tilemap][tile_generation]") {
    const TileRect area{.min = {-10, 5}, .max = {53, 52}};
    for (u64 seed = 0; seed < 50; ++seed) {
        const TileRooms rules{.count = 10,
                              .minSize = {3, 4},
                              .maxSize = {9, 8},
                              .gap = 2,
                              .corridorWidth = seed % 2 == 0 ? 1 : 2};
        const RoomLayout made = roomLayout(area, rules, seed);
        CAPTURE(seed);
        REQUIRE(made.rooms.size() >= 5);
        CHECK(made.rooms.size() <= 10);
        for (usize index = 0; index < made.rooms.size(); ++index) {
            const TileRect& room = made.rooms[index];
            const IVec2 size = room.max - room.min + IVec2{1};
            CHECK((size.x >= 3 && size.x <= 9 && size.y >= 4 && size.y <= 8));
            CHECK((area.contains(room.min - IVec2{2}) && area.contains(room.max + IVec2{2})));
            forEachCell(room, [&](IVec2 cell) { REQUIRE(made.layout.at(cell) == kRoomFloor); });
            for (usize other = 0; other < index; ++other) {
                const TileRect& next = made.rooms[other];
                CHECK((room.min.x > next.max.x + 2 || next.min.x > room.max.x + 2 ||
                       room.min.y > next.max.y + 2 || next.min.y > room.max.y + 2));
            }
        }
        const std::vector<IVec2> reached =
            connectedTiles(Tilemap{}, made.rooms.front().min, area,
                           [&](IVec2 cell) { return made.layout.at(cell) == kRoomFloor; });
        CHECK(reached.size() == countKind(made.layout, kRoomFloor));
    }

    const RoomLayout again = roomLayout(area, {}, 3);
    CHECK(again.layout == roomLayout(area, {}, 3).layout);
    CHECK(again.rooms == roomLayout(area, {}, 3).rooms);
    CHECK(fingerprint(again.layout) == 0x3543DDCD0343A27DULL);
}

TEST_CASE("roomLayout: an area too small for a room stays rock", "[scene][tilemap][tile_generation]") {
    const RoomLayout none = roomLayout({.min = {0, 0}, .max = {4, 9}}, {.minSize = {4, 4}}, 1);
    CHECK(none.rooms.empty());
    CHECK(countKind(none.layout, kRoomRock) == 50);
    // One that fits exactly is placed, once.
    const RoomLayout one = roomLayout({.min = {0, 0}, .max = {5, 5}}, {.minSize = {4, 4}}, 1);
    CHECK(one.rooms == std::vector<TileRect>{{.min = {1, 1}, .max = {4, 4}}});
    CHECK(roomLayout(TileRect{}, {}, 1).rooms.empty());
}

TEST_CASE("paintTileLayout: kinds become tiles and terrains with their edges right",
          "[scene][tilemap][tile_generation]") {
    std::array<TileId, kEdgeTileCount> tiles{};
    for (usize index = 0; index < tiles.size(); ++index) {
        tiles[index] = static_cast<TileId>(100 + index);
    }
    const std::array terrains{Terrain::edges(tiles)};
    const TileRect area{.min = {0, 0}, .max = {39, 39}};
    const TileLayout land = noiseLayout(area, {.size = 8, .limits = {0.4F, 0.6F}}, 5);

    TilemapLayer layer("ground");
    layer.setTile({50, 0}, 3);
    forEachCell(area, [&](IVec2 cell) { layer.setTile(cell, 1); });
    // Water is left as it was, grass is a terrain, and rock a tile.
    const TileLayout water = noiseLayout(area, {.size = 8, .limits = {0.4F}}, 5);
    const std::array brushes{TileBrush{.tile = 1}, TileBrush{.terrain = terrains.data()}};
    paintTileLayout(layer, water, std::span(brushes), terrains);
    CHECK(layer.tile({50, 0}) == 3);
    const std::array rock{TileBrush{.tile = 1}, TileBrush{.terrain = terrains.data()}, TileBrush{.tile = 9}};
    paintTileLayout(layer, land, rock, terrains);
    bool right = true;
    forEachCell(area, [&](IVec2 cell) {
        const TileId tile = layer.tile(cell);
        const u8 kind = land.at(cell);
        const TileId wanted = kind == 0   ? 1
                              : kind == 2 ? 9
                                          : terrains[0].tileFor(terrainNeighbors(layer, terrains[0], cell));
        right = right && tile == wanted;
    });
    CHECK(right);

    paintTileLayout(layer, TileLayout(area, 1), std::span(brushes).first(1), terrains); // no brush for 1
    CHECK(layer.tile({0, 0}) != kNoTile);
}
