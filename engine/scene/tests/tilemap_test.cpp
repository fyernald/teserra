// Tilemap: chunked, sparse layers of tile ids with dirty tracking.

#include <teserra/scene/tilemap.hpp>

#include <teserra/core/math.hpp>
#include <teserra/ecs/world.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <set>
#include <utility>

using namespace teserra;
using namespace teserra::scene;

namespace {

// Builds the layer and marks every chunk as built, like the renderer would.
void clearAllDirty(TilemapLayer& layer) {
    std::set<std::pair<i32, i32>> coords;
    layer.forEachChunk([&](IVec2 coord, const TilemapChunk&) { coords.emplace(coord.x, coord.y); });
    for (const auto& [x, y] : coords) {
        layer.clearDirty({x, y});
    }
}

} // namespace

TEST_CASE("Tilemap: chunkOf() divides by the chunk size, rounding down", "[scene][tilemap]") {
    CHECK(chunkOf({0, 0}) == IVec2{0, 0});
    CHECK(chunkOf({31, 31}) == IVec2{0, 0});
    CHECK(chunkOf({32, 0}) == IVec2{1, 0});
    CHECK(chunkOf({-1, 0}) == IVec2{-1, 0});
    CHECK(chunkOf({-32, -33}) == IVec2{-1, -2});
    CHECK(chunkOf({-33, 63}) == IVec2{-2, 1});
    CHECK(chunkOf({64, -64}) == IVec2{2, -2});
}

TEST_CASE("Tilemap: tiles are set and read back, also at chunk borders and negative coordinates",
          "[scene][tilemap]") {
    TilemapLayer layer("ground");
    CHECK(layer.name() == "ground");
    const std::array coords = std::to_array<IVec2>(
        {{0, 0}, {31, 0}, {32, 0}, {-1, 0}, {0, -1}, {-1, -1}, {-32, -32}, {-33, 31}, {100, -77}});
    TileId next = 1;
    for (const IVec2 coord : coords) {
        layer.setTile(coord, next++);
    }
    next = 1;
    for (const IVec2 coord : coords) {
        CHECK(layer.tile(coord) == next++);
    }
    // Neighbors of the set tiles are empty.
    CHECK(layer.tile({1, 0}) == kNoTile);
    CHECK(layer.tile({-2, -1}) == kNoTile);
    CHECK(layer.tile({30, 0}) == kNoTile);
    // A tile stored in its chunk at the expected index: row 0 at the bottom.
    layer.setTile({3, 2}, 9);
    const TilemapChunk* chunk = layer.chunk({0, 0});
    REQUIRE(chunk != nullptr);
    CHECK(chunk->tiles[(2 * kTilemapChunkSize) + 3] == 9);
    const TilemapChunk* negative = layer.chunk({-1, -1});
    REQUIRE(negative != nullptr);
    CHECK(negative->tiles[(31 * kTilemapChunkSize) + 31] == 6); // tile (-1, -1)
}

TEST_CASE("Tilemap: sparse layers allocate only the chunks with tiles", "[scene][tilemap]") {
    TilemapLayer layer("sparse");
    CHECK(layer.chunkCount() == 0);
    CHECK(layer.tile({5, 5}) == kNoTile);
    CHECK(layer.chunk({0, 0}) == nullptr);

    layer.setTile({5, 5}, kNoTile); // kNoTile never allocates
    CHECK(layer.chunkCount() == 0);

    layer.setTile({0, 0}, 1);
    layer.setTile({31, 31}, 1);
    layer.setTile({10'000, -10'000}, 2);
    CHECK(layer.chunkCount() == 2);
    CHECK(layer.chunk({0, 0})->tileCount == 2);

    usize visited = 0;
    layer.forEachChunk([&](IVec2 coord, const TilemapChunk& chunk) {
        ++visited;
        CHECK(layer.chunk(coord) == &chunk);
    });
    CHECK(visited == 2);
}

TEST_CASE("Tilemap: an edit marks exactly its chunk dirty", "[scene][tilemap]") {
    TilemapLayer layer("ground");
    for (i32 y = -32; y < 40; y += 8) { // chunks -1, 0 and 1 on each axis
        for (i32 x = -32; x < 40; x += 8) {
            layer.setTile({x, y}, 1);
        }
    }
    CHECK(layer.chunkCount() == 9);
    CHECK(layer.dirtyChunkCount() == 9); // new chunks are dirty
    clearAllDirty(layer);
    CHECK(layer.dirtyChunkCount() == 0);

    SECTION("a changed tile") {
        layer.setTile({-1, -1}, 2);
        CHECK(layer.dirtyChunkCount() == 1);
        CHECK(layer.chunk({-1, -1})->dirty);
    }
    SECTION("the same value marks nothing") {
        layer.setTile({0, 0}, 1);
        layer.setTile({1, 1}, kNoTile);
        CHECK(layer.dirtyChunkCount() == 0);
    }
    SECTION("tiles on both sides of a chunk border") {
        layer.setTile({31, 5}, 3);
        CHECK(layer.dirtyChunkCount() == 1);
        layer.setTile({32, 5}, 3);
        CHECK(layer.dirtyChunkCount() == 2);
        CHECK(layer.chunk({0, 0})->dirty);
        CHECK(layer.chunk({1, 0})->dirty);
    }
    SECTION("a chunk emptied of its tiles stays allocated, dirty") {
        const TilemapChunk* chunk = layer.chunk({1, 1});
        REQUIRE(chunk != nullptr);
        CHECK(chunk->tileCount == 1); // tile (32, 32)
        layer.setTile({32, 32}, kNoTile);
        CHECK(chunk->tileCount == 0);
        CHECK(chunk->dirty);
        CHECK(layer.chunkCount() == 9);
    }
    SECTION("clearDirty() of an unallocated chunk does nothing") {
        layer.clearDirty({50, 50});
        CHECK(layer.chunkCount() == 9);
    }
}

TEST_CASE("Tilemap: layers are found by name and drawn in order", "[scene][tilemap]") {
    Tilemap map{.tileSize = {0.5F, 0.5F}, .layers = {}};
    map.addLayer("ground").setTile({0, 0}, 1);
    map.addLayer("decor");
    REQUIRE(map.layers.size() == 2);
    CHECK(map.layers[0].name() == "ground");
    CHECK(map.layers[1].name() == "decor");

    TilemapLayer* ground = map.findLayer("ground");
    REQUIRE(ground != nullptr);
    CHECK(ground->tile({0, 0}) == 1);
    CHECK(map.findLayer("water") == nullptr);
    const Tilemap& constMap = map;
    CHECK(constMap.findLayer("decor") == &map.layers[1]);
}

TEST_CASE("Tilemap: is a component", "[scene][tilemap]") {
    ecs::World world;
    const ecs::Entity entity = world.create();
    Tilemap& map = world.add<Tilemap>(entity, Tilemap{.tileSize = {2.0F, 2.0F}, .layers = {}});
    map.addLayer("ground").setTile({-5, 7}, 4);
    CHECK(world.get<Tilemap>(entity).layers.front().tile({-5, 7}) == 4);
    CHECK(ecs::componentName<Tilemap>() == "Tilemap");
}

TEST_CASE("TileId: flip flags are the top bits, and tileIndex() drops them", "[scene][tilemap][flip]") {
    CHECK(tileIndex(5) == 5);
    CHECK(tileIndex(5 | kTileFlipX | kTileFlipDiagonal) == 5);
    CHECK(tileIndex(kTileFlagMask) == kNoTile);
    // A flipped tile is still a tile of a layer, and reads back with its flags.
    TilemapLayer layer("ground");
    layer.setTile({1, 2}, 7 | kTileFlipY);
    CHECK(layer.tile({1, 2}) == (7 | kTileFlipY));
    CHECK(layer.chunk({0, 0})->tileCount == 1);
}

TEST_CASE("tileArtCorner: the eight flips turn the art the way Tiled does", "[scene][tilemap][flip]") {
    // The corners of the drawn quad: top-left, top-right, bottom-left, bottom-right.
    constexpr Vec2 kTopLeft{0.0F, 0.0F};
    constexpr Vec2 kTopRight{1.0F, 0.0F};
    constexpr Vec2 kBottomLeft{0.0F, 1.0F};
    constexpr Vec2 kBottomRight{1.0F, 1.0F};
    // No flags: the art as it is.
    CHECK(tileArtCorner(1, kTopLeft) == kTopLeft);
    CHECK(tileArtCorner(1, kBottomRight) == kBottomRight);
    // Mirrored left to right: the left of the screen shows the right of the art.
    CHECK(tileArtCorner(1 | kTileFlipX, kTopLeft) == kTopRight);
    CHECK(tileArtCorner(1 | kTileFlipX, kBottomRight) == kBottomLeft);
    // Mirrored top to bottom.
    CHECK(tileArtCorner(1 | kTileFlipY, kTopLeft) == kBottomLeft);
    // Both: a half turn.
    CHECK(tileArtCorner(1 | kTileFlipX | kTileFlipY, kTopLeft) == kBottomRight);
    // Over the diagonal: the top-right of the screen shows the bottom-left of the art.
    CHECK(tileArtCorner(1 | kTileFlipDiagonal, kTopRight) == kBottomLeft);
    CHECK(tileArtCorner(1 | kTileFlipDiagonal, kTopLeft) == kTopLeft);
    // A quarter turn clockwise (diagonal and X): the art's top-left lands on the screen's top-right, so the
    // screen's top-right shows the art's top-left.
    CHECK(tileArtCorner(1 | kTileFlipDiagonal | kTileFlipX, kTopRight) == kTopLeft);
    CHECK(tileArtCorner(1 | kTileFlipDiagonal | kTileFlipX, kBottomRight) == kTopRight);
    // A quarter turn the other way (diagonal and Y): the art's top-left lands on the screen's bottom-left.
    CHECK(tileArtCorner(1 | kTileFlipDiagonal | kTileFlipY, kBottomLeft) == kTopLeft);
    // The three flags: another quarter turn, with a mirror. Every one of the eight is a different map of
    // corners.
    std::set<std::array<float, 8>> maps;
    for (TileId flags = 0; flags < 8; ++flags) {
        const TileId tile = 1 | (flags << 29U);
        const Vec2 a = tileArtCorner(tile, kTopLeft);
        const Vec2 b = tileArtCorner(tile, kTopRight);
        const Vec2 c = tileArtCorner(tile, kBottomLeft);
        maps.insert({a.x, a.y, b.x, b.y, c.x, c.y, 0.0F, 0.0F});
    }
    CHECK(maps.size() == 8);
}

// ---- Grids (ADR-0041)
// --------------------------------------------------------------------------------------

namespace {

// Every cell from (-4, -4) to (4, 4) is found again at its center and near each of its box's edges, where
// it is the only cell: a quarter of the way in from the middle of each edge.
void checkRoundTrips(const Tilemap& map) {
    for (i32 y = -4; y <= 4; ++y) {
        for (i32 x = -4; x <= 4; ++x) {
            const IVec2 coord{x, y};
            const Vec2 center = map.tileCenter(coord);
            const Vec2 half = map.tileSize / 2.0F;
            CHECK(map.tileCoordAt(center) == coord);
            CHECK(map.tileCoordAt(center + Vec2{half.x / 2.0F, 0.0F}) == coord);
            CHECK(map.tileCoordAt(center - Vec2{half.x / 2.0F, 0.0F}) == coord);
            CHECK(map.tileCoordAt(center + Vec2{0.0F, half.y / 2.0F}) == coord);
            CHECK(map.tileCoordAt(center - Vec2{0.0F, half.y / 2.0F}) == coord);
        }
    }
}

} // namespace

TEST_CASE("Tilemap grids: orthogonal cells are the squares of their boxes", "[scene][tilemap][grid]") {
    const Tilemap map{.tileSize = {2.0F, 1.0F}, .layers = {}};
    CHECK(map.tileBox({0, 0}) == TileBox{.min = {0.0F, 0.0F}, .max = {2.0F, 1.0F}});
    CHECK(map.tileBox({-1, 3}) == TileBox{.min = {-2.0F, 3.0F}, .max = {0.0F, 4.0F}});
    CHECK(map.tileCenter({-1, 3}) == Vec2{-1.0F, 3.5F});
    CHECK(map.tileCoordAt({1.99F, 0.99F}) == IVec2{0, 0});
    CHECK(map.tileCoordAt({2.0F, -0.01F}) == IVec2{1, -1});
    checkRoundTrips(map);
}

TEST_CASE("Tilemap grids: isometric cells are diamonds, x down and y up to the right",
          "[scene][tilemap][grid]") {
    const Tilemap map{
        .tileSize = {2.0F, 1.0F}, .grid = {.orientation = TileOrientation::Isometric}, .layers = {}};
    CHECK(map.tileBox({0, 0}) == TileBox{.min = {0.0F, 0.0F}, .max = {2.0F, 1.0F}});
    CHECK(map.tileBox({1, 0}) == TileBox{.min = {1.0F, -0.5F}, .max = {3.0F, 0.5F}});
    CHECK(map.tileBox({0, 1}) == TileBox{.min = {1.0F, 0.5F}, .max = {3.0F, 1.5F}});
    CHECK(map.tileBox({1, 1}) == TileBox{.min = {2.0F, 0.0F}, .max = {4.0F, 1.0F}});
    // The box's corners are outside the diamond: they belong to the neighbors.
    CHECK(map.tileCoordAt({0.1F, 0.1F}) == IVec2{0, -1});
    CHECK(map.tileCoordAt({0.1F, 0.9F}) == IVec2{-1, 0});
    CHECK(map.tileCoordAt({1.9F, 0.1F}) == IVec2{1, 0});
    CHECK(map.tileCoordAt({1.9F, 0.9F}) == IVec2{0, 1});
    checkRoundTrips(map);
}

TEST_CASE("Tilemap grids: staggered rows overlap by half a tile, every other one moved right",
          "[scene][tilemap][grid]") {
    Tilemap map{.tileSize = {2.0F, 1.0F}, .grid = {.orientation = TileOrientation::Staggered}, .layers = {}};
    CHECK(map.tileBox({0, 0}) == TileBox{.min = {0.0F, 0.0F}, .max = {2.0F, 1.0F}});
    CHECK(map.tileBox({0, 1}) == TileBox{.min = {1.0F, 0.5F}, .max = {3.0F, 1.5F}});
    CHECK(map.tileBox({0, 2}) == TileBox{.min = {0.0F, 1.0F}, .max = {2.0F, 2.0F}});
    CHECK(map.tileBox({0, -1}) == TileBox{.min = {1.0F, -0.5F}, .max = {3.0F, 0.5F}});
    // The top-left corner of cell (0, 0)'s box is in the diamond of cell (-1, 1).
    CHECK(map.tileCoordAt({0.1F, 0.9F}) == IVec2{-1, 1});
    checkRoundTrips(map);

    map.grid.staggerIndex = StaggerIndex::Even;
    CHECK(map.tileBox({0, 0}) == TileBox{.min = {1.0F, 0.0F}, .max = {3.0F, 1.0F}});
    CHECK(map.tileBox({0, 1}) == TileBox{.min = {0.0F, 0.5F}, .max = {2.0F, 1.5F}});
    checkRoundTrips(map);

    map.grid = {.orientation = TileOrientation::Staggered, .staggerAxis = StaggerAxis::X};
    CHECK(map.tileBox({1, 0}) == TileBox{.min = {1.0F, 0.5F}, .max = {3.0F, 1.5F}});
    CHECK(map.tileBox({2, 0}) == TileBox{.min = {2.0F, 0.0F}, .max = {4.0F, 1.0F}});
    checkRoundTrips(map);
}

TEST_CASE("Tilemap grids: hexagonal rows and columns step by half a tile and half a side",
          "[scene][tilemap][grid]") {
    Tilemap map{.tileSize = {2.0F, 2.0F},
                .grid = {.orientation = TileOrientation::Hexagonal, .hexSideLength = 1.0F},
                .layers = {}};
    CHECK(map.tileBox({0, 1}) == TileBox{.min = {1.0F, 1.5F}, .max = {3.0F, 3.5F}});
    CHECK(map.tileBox({1, 2}) == TileBox{.min = {2.0F, 3.0F}, .max = {4.0F, 5.0F}});
    // Near the slanted edge between (0, 0) and the moved row above it, the nearer center wins.
    CHECK(map.tileCoordAt({1.1F, 1.9F}) == IVec2{0, 0});
    CHECK(map.tileCoordAt({1.9F, 2.1F}) == IVec2{0, 1});
    checkRoundTrips(map);

    map.grid.staggerAxis = StaggerAxis::X;
    CHECK(map.tileBox({1, 0}) == TileBox{.min = {1.5F, 1.0F}, .max = {3.5F, 3.0F}});
    CHECK(map.tileBox({2, 1}) == TileBox{.min = {3.0F, 2.0F}, .max = {5.0F, 4.0F}});
    checkRoundTrips(map);
}

TEST_CASE("Tilemap grids: a tile's art sits on the bottom-left of its box, at its size and offset",
          "[scene][tilemap][grid]") {
    Tilemap map{.tileSize = {2.0F, 1.0F}, .grid = {.orientation = TileOrientation::Isometric}, .layers = {}};
    CHECK(map.tileArtBox({1, 0}) == map.tileBox({1, 0}));

    map.artSize = {2.0F, 3.0F};
    map.artOffset = {0.5F, -0.25F};
    CHECK(map.tileArtBox({1, 0}) == TileBox{.min = {1.5F, -0.75F}, .max = {3.5F, 2.25F}});
}
