// The edits of a tilemap tool (#1033): strokes, rectangles and fills with tiles and terrains give the tiles
// that the engine's terrains give in code, each is one step that undoes to the same file, and what changes
// nothing is no step.

#include <teserra/editor/tile_edits.hpp>

#include <teserra/scene/transform.hpp>

#include "editor_test_scene.hpp"
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::editor;
using scene::kNoTile;
using scene::Terrain;
using scene::TileBrush;
using scene::TileId;
using scene::Tilemap;
using scene::TilemapLayer;
using scene::TileRect;
using teserra::editor::test::redo;
using teserra::editor::test::undo;

namespace {

// Terrains whose tiles are `first` and the ones after it.
template <usize Count>
std::array<TileId, Count> tilesFrom(TileId first) {
    std::array<TileId, Count> tiles{};
    for (usize index = 0; index < Count; ++index) {
        tiles[index] = first + static_cast<TileId>(index);
    }
    return tiles;
}

Terrain edges(TileId first) {
    return Terrain::edges(tilesFrom<scene::kEdgeTileCount>(first));
}

Terrain blob(TileId first) {
    return Terrain::blob(tilesFrom<scene::kBlobTileCount>(first));
}

Terrain corners(TileId first) {
    std::array<TileId, scene::kCornerTileCount> tiles = tilesFrom<scene::kCornerTileCount>(first);
    tiles[0] = kNoTile;
    return Terrain::corners(tiles);
}

// Whether the two layers hold the same tiles in `area`.
bool sameTiles(const TilemapLayer& a, const TilemapLayer& b, const TileRect& area) {
    for (i32 y = area.min.y; y <= area.max.y; ++y) {
        for (i32 x = area.min.x; x <= area.max.x; ++x) {
            if (a.tile({x, y}) != b.tile({x, y})) {
                return false;
            }
        }
    }
    return true;
}

// A document with a map of one layer, "ground", which is saved.
struct MapDocument {
    MapDocument() {
        const Result<ecs::Entity> made = createMap();
        REQUIRE(made.has_value());
        map = *made;
        REQUIRE(addTileLayer(document, map, "ground").has_value());
        document.markSaved();
        target.map = map;
    }

    Result<ecs::Entity> createMap() {
        ecs::Entity made{};
        const Result<void> changed =
            document.change("Create map", {}, [&](ecs::World& world) -> Result<void> {
                made = world.create();
                world.add<scene::Transform>(made);
                world.add<Tilemap>(made);
                return {};
            });
        if (!changed) {
            return Unexpected(changed.error());
        }
        return made;
    }

    [[nodiscard]] const TilemapLayer& ground() { return document.world().get<Tilemap>(map).layers.front(); }

    [[nodiscard]] std::string file() {
        const Result<std::string> text = document.save();
        REQUIRE(text.has_value());
        return *text;
    }

    scene::SceneSchema schema = scene::SceneSchema::builtIn();
    scene::Scene edited{"Edited"};
    Document document{edited, schema,
                      DocumentOptions{.newId = [next = u64{0x100}]() mutable { return next++; }}};
    ecs::Entity map{};
    TileTarget target{};
};

} // namespace

TEST_CASE("Tile edits: an area of a terrain has the tiles of paintTerrain(), and undoes in one step",
          "[editor][tiles]") {
    const TileRect area{.min = {-10, -20}, .max = {53, 43}}; // 64 x 64, over chunk borders
    const TileRect round{.min = area.min - IVec2{2}, .max = area.max + IVec2{2}};
    for (const Terrain& terrain : {edges(100), blob(200), corners(300)}) {
        TilemapLayer painted("code");
        for (i32 y = area.min.y; y <= area.max.y; ++y) {
            for (i32 x = area.min.x; x <= area.max.x; ++x) {
                scene::paintTerrain(painted, terrain, {x, y});
            }
        }

        MapDocument level;
        const std::string empty = level.file();
        const TileBrush brush{.terrain = &terrain};
        REQUIRE(paintTileRect(level.document, level.target, area, brush).has_value());
        CHECK(sameTiles(level.ground(), painted, round));
        const std::string full = level.file();
        CHECK(level.document.undoLabel() == "Paint tiles");
        REQUIRE(undo(level.document));
        CHECK(level.file() == empty);
        CHECK_FALSE(level.document.modified());
        REQUIRE(redo(level.document));
        CHECK(level.file() == full);
        REQUIRE(undo(level.document));

        // The same area as one stroke, row by row, and as a fill.
        for (i32 y = area.min.y; y <= area.max.y; ++y) {
            REQUIRE(paintTiles(level.document, level.target, {area.min.x, y}, {area.max.x, y}, brush, 7)
                        .has_value());
        }
        level.document.closeGesture();
        CHECK(level.file() == full);
        REQUIRE(undo(level.document));
        CHECK(level.file() == empty);
        REQUIRE(fillTiles(level.document, level.target, {0, 0}, area, brush).has_value());
        CHECK(level.document.undoLabel() == "Fill tiles");
        CHECK(level.file() == full);
        REQUIRE(undo(level.document));
        CHECK(level.file() == empty);
    }
}

TEST_CASE("Tile edits: a stroke has no gaps, and each stroke is a step of its own", "[editor][tiles]") {
    MapDocument level;
    const TileBrush brush{.tile = 5 | scene::kTileFlipX};
    REQUIRE(paintTiles(level.document, level.target, {0, 0}, {0, 0}, brush, 1).has_value());
    REQUIRE(paintTiles(level.document, level.target, {0, 0}, {6, 3}, brush, 1).has_value());
    const std::string first = level.file();
    level.document.closeGesture();
    for (const IVec2 cell : scene::tilesOnLine(Tilemap{}, {0, 0}, {6, 3})) {
        CHECK(level.ground().tile(cell) == brush.tile);
    }

    // The next stroke erases a part, and crosses cells that are empty already.
    REQUIRE(paintTiles(level.document, level.target, {0, 5}, {0, 4}, TileBrush{}, 2).has_value());
    CHECK(level.document.undoLabel() == "Paint tiles"); // nothing was erased yet
    REQUIRE(paintTiles(level.document, level.target, {0, 4}, {0, 0}, TileBrush{}, 2).has_value());
    CHECK(level.document.undoLabel() == "Erase tiles");
    CHECK(level.ground().tile({0, 0}) == kNoTile);
    REQUIRE(undo(level.document));
    CHECK(level.file() == first);
    REQUIRE(undo(level.document));
    CHECK_FALSE(level.document.modified());
}

TEST_CASE("Tile edits: what changes no tile is no step", "[editor][tiles]") {
    MapDocument level;
    const std::array terrains{edges(100), corners(300)};
    level.target.terrains = terrains;
    const TileRect area{.min = {0, 0}, .max = {4, 4}};
    REQUIRE(paintTileRect(level.document, level.target, area, TileBrush{}).has_value());
    CHECK_FALSE(level.document.modified());

    for (const TileBrush& brush : {TileBrush{.tile = 9}, TileBrush{.tile = 104}, // a terrain's, by hand
                                   TileBrush{.terrain = &terrains[0]}, TileBrush{.terrain = &terrains[1]}}) {
        REQUIRE(paintTileRect(level.document, level.target, area, brush).has_value());
        CHECK(level.document.modified());
        level.document.markSaved();
        REQUIRE(paintTileRect(level.document, level.target, area, brush).has_value());
        REQUIRE(paintTiles(level.document, level.target, {1, 1}, {3, 2}, brush, 3).has_value());
        REQUIRE(fillTiles(level.document, level.target, {1, 1}, area, brush).has_value());
        CHECK_FALSE(level.document.modified());
    }
}

TEST_CASE("Tile edits: a terrain painted over or erased keeps its edges right", "[editor][tiles]") {
    const std::array terrains{blob(100), edges(200), corners(300)};
    const TileRect area{.min = {0, 0}, .max = {7, 7}};
    MapDocument level;
    level.target.terrains = terrains;
    REQUIRE(
        paintTileRect(level.document, level.target, area, TileBrush{.terrain = &terrains[0]}).has_value());

    // A path of another terrain, a rock and a hole: every tile of the grass is the one for its neighbors.
    REQUIRE(paintTiles(level.document, level.target, {0, 3}, {7, 3}, TileBrush{.terrain = &terrains[1]})
                .has_value());
    REQUIRE(paintTiles(level.document, level.target, {5, 6}, {5, 6}, TileBrush{.tile = 9}).has_value());
    REQUIRE(paintTiles(level.document, level.target, {2, 1}, {2, 1}, TileBrush{}).has_value());
    CHECK(level.ground().tile({5, 6}) == 9);
    CHECK(level.ground().tile({2, 1}) == kNoTile);
    for (i32 y = 0; y <= 7; ++y) {
        for (i32 x = 0; x <= 7; ++x) {
            const TileId tile = level.ground().tile({x, y});
            for (const Terrain& terrain : {terrains[0], terrains[1]}) {
                if (terrain.contains(tile)) {
                    CHECK(tile == terrain.tileFor(scene::terrainNeighbors(level.ground(), terrain, {x, y})));
                }
            }
        }
    }
    CHECK(terrains[1].contains(level.ground().tile({4, 3})));

    // A corners terrain gives way to a tile without its neighbors changing, and an erased cell takes its
    // corners away from them.
    const std::string before = level.file();
    REQUIRE(
        paintTileRect(level.document, level.target, area, TileBrush{.terrain = &terrains[2]}).has_value());
    const TileId whole = terrains[2].tileFor(0xFF);
    CHECK(level.ground().tile({4, 4}) == whole);
    REQUIRE(paintTiles(level.document, level.target, {3, 4}, {3, 4}, TileBrush{.tile = 9}).has_value());
    CHECK(level.ground().tile({4, 4}) == whole);
    REQUIRE(paintTiles(level.document, level.target, {5, 4}, {5, 4}, TileBrush{}).has_value());
    CHECK(level.ground().tile({5, 4}) == kNoTile);
    CHECK(level.ground().tile({4, 4}) ==
          terrains[2].tileFor(scene::neighbor::kNorthWest | scene::neighbor::kSouthWest));
    for (int step = 0; step < 3; ++step) {
        REQUIRE(undo(level.document));
    }
    CHECK(level.file() == before);
}

TEST_CASE("Tile edits: a fill takes the area that holds the same, and stops at the bounds",
          "[editor][tiles]") {
    MapDocument level;
    const std::array terrains{edges(100)};
    level.target.terrains = terrains;
    const TileRect view{.min = {0, 0}, .max = {9, 9}};
    // A pond of the terrain, 4 x 4, whose tiles all differ from the middle ones.
    REQUIRE(paintTileRect(level.document, level.target, {.min = {2, 2}, .max = {5, 5}},
                          TileBrush{.terrain = &terrains[0]})
                .has_value());
    REQUIRE(fillTiles(level.document, level.target, {3, 3}, view, TileBrush{.tile = 7}).has_value());
    CHECK(level.ground().tile({2, 2}) == 7);
    CHECK(level.ground().tile({5, 5}) == 7);
    CHECK(level.ground().tile({6, 5}) == kNoTile);

    // Tiles that differ only in how they are flipped are the same area.
    REQUIRE(paintTiles(level.document, level.target, {3, 3}, {3, 3}, TileBrush{.tile = 7 | scene::kTileFlipY})
                .has_value());
    REQUIRE(fillTiles(level.document, level.target, {2, 2}, view, TileBrush{.tile = 8}).has_value());
    CHECK(level.ground().tile({3, 3}) == 8);

    REQUIRE(fillTiles(level.document, level.target, {0, 0}, view, TileBrush{.tile = 1}).has_value());
    CHECK(level.ground().tile({9, 9}) == 1);
    CHECK(level.ground().tile({10, 9}) == kNoTile);
    CHECK(level.ground().tile({4, 4}) == 8);
    REQUIRE(fillTiles(level.document, level.target, {0, 0}, view, TileBrush{}).has_value());
    CHECK(level.ground().tile({9, 9}) == kNoTile);
}

TEST_CASE("Tile edits: a generated area is one step, and the same for the same seed", "[editor][tiles]") {
    const std::array terrains{blob(100), edges(200)};
    const std::array brushes{TileBrush{.terrain = &terrains[0]}, TileBrush{.terrain = &terrains[1]},
                             TileBrush{.tile = 9}};
    const TileRect area{.min = {-8, -8}, .max = {55, 55}};
    std::array<std::string, 2> files;
    for (std::string& file : files) {
        MapDocument level;
        level.target.terrains = terrains;
        const std::string empty = level.file();
        const scene::TileLayout land = scene::noiseLayout(area, {.limits = {0.4F, 0.6F}}, 33);
        REQUIRE(paintLayout(level.document, level.target, land, brushes).has_value());
        CHECK(level.document.undoLabel() == "Generate tiles");
        file = level.file();
        CHECK(file != empty);
        REQUIRE(undo(level.document));
        CHECK(level.file() == empty);
        CHECK_FALSE(level.document.modified());
        REQUIRE(redo(level.document));
        CHECK(level.file() == file);

        // Rooms dug into it are a step of their own.
        const std::array digs{TileBrush{.tile = 9}, TileBrush{}};
        REQUIRE(paintLayout(level.document, level.target, scene::roomLayout(area, {}, 33).layout, digs)
                    .has_value());
        REQUIRE(undo(level.document));
        CHECK(level.file() == file);
    }
    CHECK(files[0] == files[1]);
}

TEST_CASE("Tile edits: no map or no layer is an error that leaves no step", "[editor][tiles]") {
    MapDocument level;
    const TileBrush brush{.tile = 1};
    level.target.layer = 1;
    CHECK_FALSE(paintTiles(level.document, level.target, {0, 0}, {1, 0}, brush).has_value());
    REQUIRE(addTileLayer(level.document, level.map, "walls").has_value());
    REQUIRE(paintTiles(level.document, level.target, {0, 0}, {1, 0}, brush).has_value());
    CHECK(level.ground().tile({0, 0}) == kNoTile);
    CHECK(level.document.world().get<Tilemap>(level.map).layers[1].tile({1, 0}) == 1);

    level.document.markSaved();
    level.target.map = ecs::Entity{};
    CHECK_FALSE(
        fillTiles(level.document, level.target, {0, 0}, {.min = {0, 0}, .max = {1, 1}}, brush).has_value());
    CHECK_FALSE(addTileLayer(level.document, ecs::Entity{}, "none").has_value());
    CHECK_FALSE(level.document.modified());
}
