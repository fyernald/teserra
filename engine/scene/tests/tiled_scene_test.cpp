// Tiled maps in a scene: tile layers become a Tilemap with rows flipped to +Y up, the tileset becomes a
// Tileset with "solid" tiles and their shapes, and object rectangles land in the map's local space.

#include <teserra/assets/asset_registry.hpp>
#include <teserra/assets/mount_table.hpp>
#include <teserra/assets/tiled.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/rhi_null/null_device.hpp>
#include <teserra/scene/tiled.hpp>
#include <teserra/test/memory_file_system.hpp>
#include <teserra/test/png.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <memory>
#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::scene;
using Catch::Matchers::ContainsSubstring;

namespace {

// A 3x2 map of 16-pixel tiles: tileset "terrain" (gids 1-4, tile 1 solid) and "props" (gids 5-6).
assets::TiledMap twoRowMap() {
    assets::TiledMap map{.size = {3, 2}, .tileSize = {16, 16}};
    map.tilesets.push_back({.firstGid = 1,
                            .name = "terrain",
                            .image = "assets://tiles/terrain.png",
                            .imageSize = {32, 32},
                            .tileSize = {16, 16},
                            .columns = 2,
                            .tileCount = 4,
                            .tiles = {{.id = 1, .properties = {{{.name = "solid", .value = true}}}},
                                      {.id = 2, .properties = {{{.name = "solid", .value = false}}}}}});
    map.tilesets.push_back(
        {.firstGid = 5, .name = "props", .image = "assets://tiles/props.png", .tileCount = 2});
    // Top row first, as Tiled stores it.
    map.tileLayers.push_back({.name = "ground", .size = {3, 2}, .gids = {1, 2, 0, 3, 4, 4}});
    return map;
}

} // namespace

TEST_CASE("Tiled in a scene: tile layers become a Tilemap with the bottom row at y = 0", "[scene][tiled]") {
    const Result<Tilemap> converted = tilemapFromTiled(twoRowMap());
    REQUIRE(converted.has_value());
    const Tilemap& tilemap = converted.value();
    CHECK(tilemap.tileSize == Vec2{1.0F, 1.0F}); // 16 pixels at 16 pixels per unit
    REQUIRE(tilemap.layers.size() == 1);
    const TilemapLayer& ground = tilemap.layers[0];
    CHECK(ground.name() == "ground");
    // Tiled's bottom row (3, 4, 4) is y = 0, its top row (1, 2, -) is y = 1.
    CHECK(ground.tile({0, 0}) == 3);
    CHECK(ground.tile({1, 0}) == 4);
    CHECK(ground.tile({2, 0}) == 4);
    CHECK(ground.tile({0, 1}) == 1);
    CHECK(ground.tile({1, 1}) == 2);
    CHECK(ground.tile({2, 1}) == kNoTile);

    CHECK(tilemapFromTiled(twoRowMap(), 0, 32.0F).value().tileSize == Vec2{0.5F, 0.5F});
}

TEST_CASE("Tiled in a scene: an infinite map's tiles left of and above its origin keep their places",
          "[scene][tiled]") {
    // Tiled's tiles (-1, -1) and (0, -1), the row above the map's top row, as an infinite map keeps them.
    assets::TiledMap map = twoRowMap();
    map.infinite = true;
    map.tileLayers[0] = {.name = "ground", .start = {-1, -1}, .size = {2, 1}, .gids = {1, 2}};
    const Tilemap tilemap = tilemapFromTiled(map).value();
    // The map is 2 rows high, so Tiled's row -1 is y = 2 and column -1 is x = -1.
    CHECK(tilemap.layers[0].tile({-1, 2}) == 1);
    CHECK(tilemap.layers[0].tile({0, 2}) == 2);
    // An object at the tile's top-left corner, in Tiled's pixels, is at that tile's top-left corner.
    CHECK(tiledPointInMap(map, {-16.0F, -16.0F}) == Vec2{-1.0F, 3.0F});

    // Errors name Tiled's tile.
    map.tileLayers[0].gids[0] = 6;
    CHECK_THAT(tilemapFromTiled(map).error().message,
               ContainsSubstring("Layer 'ground': tile (-1, -1) is from tileset 'props'"));

    // A row that would be beyond the reach of a tilemap's coordinates.
    map.size.y = 2147483647U;
    map.tileLayers[0] = {.name = "ground", .start = {0, -2}, .size = {1, 1}, .gids = {1}};
    const Result<Tilemap> far = tilemapFromTiled(map);
    REQUIRE_FALSE(far.has_value());
    CHECK(far.error().code == ErrorCode::Unsupported);
    CHECK_THAT(far.error().message, ContainsSubstring("Layer 'ground': tile (0, -2) is further"));
}

TEST_CASE("Tiled in a scene: tiles of another tileset and bad arguments fail", "[scene][tiled]") {
    assets::TiledMap map = twoRowMap();
    map.tileLayers[0].gids[2] = 6; // a prop at Tiled tile (2, 0)
    const Result<Tilemap> mixed = tilemapFromTiled(map);
    REQUIRE_FALSE(mixed.has_value());
    CHECK(mixed.error().code == ErrorCode::Unsupported);
    CHECK_THAT(mixed.error().message,
               ContainsSubstring("Layer 'ground': tile (2, 0) is from tileset 'props'"));

    // The props tileset alone: its ids count from 1 again, and terrain tiles fail.
    assets::TiledMap props = twoRowMap();
    props.tileLayers[0].gids = {5, 6, 0, 0, 0, 5};
    const Tilemap propsMap = tilemapFromTiled(props, 1).value();
    CHECK(propsMap.layers[0].tile({0, 1}) == 1);
    CHECK(propsMap.layers[0].tile({1, 1}) == 2);
    CHECK_FALSE(tilemapFromTiled(twoRowMap(), 1).has_value());

    CHECK(tilemapFromTiled(twoRowMap(), 2).error().code == ErrorCode::InvalidArgument);
    CHECK(tilemapFromTiled(twoRowMap(), 0, 0.0F).error().code == ErrorCode::InvalidArgument);
}

TEST_CASE("Tiled in a scene: the tileset becomes a Tileset with solid tiles", "[scene][tiled]") {
    test::MemoryFileSystem files;
    const std::vector<u8> texels(usize{34} * 34 * 4, 200);
    files.addFile("/game/assets/tiles/terrain.png", test::writePng(34, 34, test::PngColor::Rgba, texels));
    assets::MountTable mounts{files};
    REQUIRE(mounts.mount("assets", "/game/assets"));
    const std::unique_ptr<rhi::null::NullDevice> device = rhi::null::createHeadlessDevice({});
    assets::AssetRegistry registry{{.mounts = &mounts}};
    REQUIRE(renderer::registerAssetLoaders(registry, *device));

    assets::TiledTileset source = twoRowMap().tilesets[0];
    source.margin = 1;
    source.spacing = 0;
    const Result<Tileset> tileset = tilesetFromTiled(source, registry);
    REQUIRE(tileset.has_value());
    CHECK(tileset->tileCount() == 4);
    CHECK_FALSE(tileset->isSolid(1));
    CHECK(tileset->isSolid(2)); // Tiled tile id 1
    CHECK_FALSE(tileset->isSolid(3));
    CHECK(tileset->sheet().texture().isLoaded());
    // The second cell starts after the 1-pixel margin and one 16-pixel tile.
    CHECK(tileset->sheet().regions()[1].position == UVec2{17, 1});
}

TEST_CASE("Tiled in a scene: object rectangles in the map's local space", "[scene][tiled]") {
    const assets::TiledMap map = twoRowMap(); // 32 pixels tall
    const assets::TiledObject spawn{.position = {8.0F, 4.0F}, .size = {16.0F, 8.0F}};
    const Aabb bounds = tiledObjectBounds(map, spawn);
    CHECK(bounds.min == Vec3{0.5F, 1.25F, 0.0F}); // y: (32 - 4 - 8) / 16
    CHECK(bounds.max == Vec3{1.5F, 1.75F, 0.0F});

    // A text is laid out in its rectangle, which is its box.
    const assets::TiledObject sign{
        .shape = assets::TiledObjectShape::Text, .position = {8.0F, 4.0F}, .size = {16.0F, 8.0F}};
    CHECK(tiledObjectBounds(map, sign).min == bounds.min);
    CHECK(tiledObjectBounds(map, sign).max == bounds.max);
}

TEST_CASE("Tiled in a scene: the boxes of points, polygons, polylines and tile objects", "[scene][tiled]") {
    const assets::TiledMap map = twoRowMap(); // 32 pixels tall
    using assets::TiledObject;
    using assets::TiledObjectShape;

    const TiledObject point{.shape = TiledObjectShape::Point, .position = {8.0F, 4.0F}};
    const Aabb atPoint = tiledObjectBounds(map, point);
    CHECK(atPoint.min == Vec3{0.5F, 1.75F, 0.0F}); // y: (32 - 4) / 16
    CHECK(atPoint.max == atPoint.min);

    // Points around the position, not through it: the box is the points' alone.
    const TiledObject triangle{.shape = TiledObjectShape::Polygon,
                               .position = {16.0F, 8.0F},
                               .points = {{-8.0F, 4.0F}, {8.0F, 4.0F}, {0.0F, 12.0F}}};
    const Aabb aroundTriangle = tiledObjectBounds(map, triangle);
    CHECK(aroundTriangle.min == Vec3{0.5F, 0.75F, 0.0F}); // pixels (8, 20) at the bottom left
    CHECK(aroundTriangle.max == Vec3{1.5F, 1.25F, 0.0F}); // pixels (24, 12) at the top right

    const TiledObject line{.shape = TiledObjectShape::Polyline,
                           .position = {0.0F, 16.0F},
                           .points = {{0.0F, 0.0F}, {32.0F, 0.0F}}};
    const Aabb alongLine = tiledObjectBounds(map, line);
    CHECK(alongLine.min == Vec3{0.0F, 1.0F, 0.0F});
    CHECK(alongLine.max == Vec3{2.0F, 1.0F, 0.0F});

    // Tiled places a tile object by its bottom-left corner.
    const TiledObject chest{
        .shape = TiledObjectShape::Tile, .position = {16.0F, 32.0F}, .size = {16.0F, 16.0F}, .gid = 3};
    const Aabb aroundChest = tiledObjectBounds(map, chest);
    CHECK(aroundChest.min == Vec3{1.0F, 0.0F, 0.0F});
    CHECK(aroundChest.max == Vec3{2.0F, 1.0F, 0.0F});

    CHECK(tiledPointInMap(map, triangle.position + triangle.points[2]) == Vec2{1.0F, 0.75F});
    CHECK(tiledPointInMap(map, {16.0F, 0.0F}, 32.0F) == Vec2{0.5F, 1.0F});
}

// ---- Orientations (ADR-0041)
// -------------------------------------------------------------------------------

namespace {

// Where Tiled draws the bottom-left corner of tile (column, row)'s box in a staggered or hexagonal map, in
// its pixels: its hexagonal renderer's layout, written out here to check the conversion against.
Vec2 tiledBoxBottomLeft(const assets::TiledMap& map, i32 column, i32 row) {
    const Vec2 tile{map.tileSize};
    const f32 side =
        map.orientation == assets::TiledOrientation::Hexagonal ? static_cast<f32>(map.hexSideLength) : 0.0F;
    const auto moved = [&](i32 index) {
        return ((index & 1) != 0) == (map.staggerIndex == assets::TiledStaggerIndex::Odd);
    };
    Vec2 topLeft{0.0F};
    if (map.staggerAxis == assets::TiledStaggerAxis::Y) {
        topLeft = {(static_cast<f32>(column) * tile.x) + (moved(row) ? tile.x / 2.0F : 0.0F),
                   static_cast<f32>(row) * (tile.y + side) / 2.0F};
    } else {
        topLeft = {static_cast<f32>(column) * (tile.x + side) / 2.0F,
                   (static_cast<f32>(row) * tile.y) + (moved(column) ? tile.y / 2.0F : 0.0F)};
    }
    return topLeft + Vec2{0.0F, tile.y};
}

} // namespace

TEST_CASE("Tiled in a scene: a map's orientation, stagger and tile offset become the tilemap's grid and art",
          "[scene][tiled][orientation]") {
    assets::TiledMap map = twoRowMap();
    map.orientation = assets::TiledOrientation::Isometric;
    const Tilemap isometric = tilemapFromTiled(map).value();
    CHECK(isometric.grid == TileGrid{.orientation = TileOrientation::Isometric});
    CHECK(isometric.artSize == Vec2{0.0F}); // the map's tile size: the art fills the box
    CHECK(isometric.artOffset == Vec2{0.0F});

    map.orientation = assets::TiledOrientation::Hexagonal;
    map.hexSideLength = 8;
    map.tilesets[0].tileSize = {16, 32};
    map.tilesets[0].tileOffset = {4, -8};
    const Tilemap hexagonal = tilemapFromTiled(map).value();
    CHECK(hexagonal.grid.orientation == TileOrientation::Hexagonal);
    CHECK(hexagonal.grid.hexSideLength == 0.5F);
    CHECK(hexagonal.artSize == Vec2{1.0F, 2.0F});
    CHECK(hexagonal.artOffset == Vec2{0.25F, 0.5F}); // Tiled's offset is y down
}

TEST_CASE("Tiled in a scene: staggered and hexagonal tiles land where Tiled draws them",
          "[scene][tiled][orientation]") {
    using assets::TiledOrientation;
    using assets::TiledStaggerAxis;
    using assets::TiledStaggerIndex;
    for (const TiledOrientation orientation : {TiledOrientation::Staggered, TiledOrientation::Hexagonal}) {
        for (const TiledStaggerAxis axis : {TiledStaggerAxis::Y, TiledStaggerAxis::X}) {
            for (const TiledStaggerIndex index : {TiledStaggerIndex::Odd, TiledStaggerIndex::Even}) {
                for (const u32 height : {4U, 5U}) {
                    assets::TiledMap map = twoRowMap();
                    map.orientation = orientation;
                    map.staggerAxis = axis;
                    map.staggerIndex = index;
                    map.hexSideLength = orientation == TiledOrientation::Hexagonal ? 8 : 0;
                    map.size = {6, height};
                    const Tilemap tilemap = tilemapFromTiled(map).value();
                    for (i32 row = 0; row < static_cast<i32>(height); ++row) {
                        for (i32 column = 0; column < 6; ++column) {
                            const IVec2 coord{column, static_cast<i32>(height) - 1 - row};
                            CAPTURE(orientation, axis, index, height, column, row);
                            CHECK(tilemap.tileBox(coord).min ==
                                  tiledPointInMap(map, tiledBoxBottomLeft(map, column, row)));
                        }
                    }
                }
            }
        }
    }
}

TEST_CASE("Tiled in a scene: isometric tiles and objects land where Tiled draws them",
          "[scene][tiled][orientation]") {
    assets::TiledMap map = twoRowMap();
    map.orientation = assets::TiledOrientation::Isometric;
    map.tileSize = {32, 16}; // in world units 2 x 1
    const Tilemap tilemap = tilemapFromTiled(map).value();
    // Tiled's isometric object positions count tile heights along its column and row: the left corner of
    // tile (column, row) is at pixels (column, row + 1) times 16.
    for (i32 row = 0; row < 2; ++row) {
        for (i32 column = 0; column < 3; ++column) {
            const Vec2 left = tiledPointInMap(map, Vec2{IVec2{column, row + 1} * 16});
            CHECK(left == tilemap.tileBox({column, 1 - row}).min + Vec2{0.0F, 0.5F});
        }
    }

    using assets::TiledObject;
    using assets::TiledObjectShape;
    // A rectangle over tile (0, 0) is its diamond, whose box is the tile's.
    const TiledObject area{.position = {0.0F, 0.0F}, .size = {16.0F, 16.0F}};
    const Aabb aroundArea = tiledObjectBounds(map, area);
    CHECK(aroundArea.min == Vec3{tilemap.tileBox({0, 1}).min, 0.0F});
    CHECK(aroundArea.max == Vec3{tilemap.tileBox({0, 1}).max, 0.0F});

    // A tile object stands upright on the middle of its bottom edge.
    const TiledObject tree{
        .shape = TiledObjectShape::Tile, .position = {16.0F, 16.0F}, .size = {32.0F, 48.0F}, .gid = 3};
    const Aabb aroundTree = tiledObjectBounds(map, tree);
    CHECK(aroundTree.min == Vec3{1.0F, 0.5F, 0.0F}); // the point (2, 0.5), less half the width
    CHECK(aroundTree.max == Vec3{3.0F, 3.5F, 0.0F});
}

TEST_CASE("Tiled in a scene: a hexagonal map's tile turned by 60 degrees fails",
          "[scene][tiled][orientation]") {
    assets::TiledMap map = twoRowMap();
    map.orientation = assets::TiledOrientation::Hexagonal;
    map.tileLayers[0].gids[1] |= assets::kTiledGidFlipDiagonal;
    const Result<Tilemap> converted = tilemapFromTiled(map);
    REQUIRE_FALSE(converted.has_value());
    CHECK(converted.error().code == ErrorCode::Unsupported);
    CHECK_THAT(converted.error().message,
               ContainsSubstring("Layer 'ground': tile (1, 0) is turned by 60 degrees"));

    // In other maps the flag is the diagonal flip of any tile.
    map.orientation = assets::TiledOrientation::Staggered;
    CHECK(tilemapFromTiled(map).has_value());
}

TEST_CASE("Tiled in a scene: the flip flags of a gid become the flags of the tile", "[scene][tiled][flip]") {
    assets::TiledMap map = twoRowMap();
    // The tile 2 mirrored left to right, the tile 4 turned a quarter turn (diagonal and horizontal), and a
    // flag on no tile at all, which is no tile.
    map.tileLayers[0].gids = {2U | assets::kTiledGidFlipX,
                              4U | assets::kTiledGidFlipDiagonal | assets::kTiledGidFlipX,
                              assets::kTiledGidFlipY,
                              3,
                              4,
                              4};
    const Result<Tilemap> converted = tilemapFromTiled(map);
    REQUIRE(converted.has_value());
    const TilemapLayer& ground = converted->layers[0];
    CHECK(ground.tile({0, 1}) == (2 | kTileFlipX));
    CHECK(ground.tile({1, 1}) == (4 | kTileFlipDiagonal | kTileFlipX));
    CHECK(ground.tile({2, 1}) == kNoTile);
    CHECK(ground.tile({0, 0}) == 3);
    CHECK(tileIndex(ground.tile({1, 1})) == 4);
}

TEST_CASE("Tiled in a scene: the shape and one_way properties of a tile", "[scene][tiled][collision]") {
    test::MemoryFileSystem files;
    assets::MountTable mounts{files};
    const std::unique_ptr<rhi::null::NullDevice> device = rhi::null::createHeadlessDevice({});
    assets::AssetRegistry registry{{.mounts = &mounts}};
    REQUIRE(renderer::registerAssetLoaders(registry, *device));

    assets::TiledTileset source = twoRowMap().tilesets[0];
    source.tiles = {
        {.id = 0,
         .properties = {{{.name = "solid", .value = true},
                         {.name = "shape", .value = std::string("slope")}}}},
        {.id = 3,
         .properties = {{{.name = "solid", .value = true},
                         {.name = "shape", .value = std::string("half-bottom")},
                         {.name = "one_way", .value = true}}}},
    };
    const Result<Tileset> tileset = tilesetFromTiled(source, registry);
    REQUIRE(tileset.has_value());
    CHECK(tileset->collision(1) == TileCollision{.solid = true, .shape = TileShape::Slope});
    CHECK(tileset->collision(4) ==
          TileCollision{.solid = true, .shape = TileShape::HalfBottom, .oneWay = true});
    CHECK(tileset->collision(2) == TileCollision{});
    // The shape stays as drawn; the sweep turns it by the tile's flip flags.
    CHECK(tileset->collision(1 | kTileFlipX).shape == TileShape::Slope);

    source.tiles[0].properties.items[1].value = std::string("ramp");
    const Result<Tileset> unknown = tilesetFromTiled(source, registry);
    REQUIRE_FALSE(unknown.has_value());
    CHECK(unknown.error().code == ErrorCode::InvalidData);
    CHECK_THAT(unknown.error().message,
               ContainsSubstring("Tileset 'terrain', tile 0: no tile shape is called 'ramp'"));
}

TEST_CASE("Tiled in a scene: a tile's collision shapes make it solid with the shape they outline",
          "[scene][tiled][collision]") {
    test::MemoryFileSystem files;
    assets::MountTable mounts{files};
    const std::unique_ptr<rhi::null::NullDevice> device = rhi::null::createHeadlessDevice({});
    assets::AssetRegistry registry{{.mounts = &mounts}};
    REQUIRE(renderer::registerAssetLoaders(registry, *device));
    using assets::TiledObject;
    using assets::TiledObjectShape;

    // As Tiled's collision editor draws them on 16-pixel tiles, a corner a fraction of a pixel off.
    const TiledObject lowerHalf{.position = {0.0F, 8.0F}, .size = {16.0F, 8.0F}};
    const TiledObject rising{.shape = TiledObjectShape::Polygon,
                             .position = {0.0F, 16.0F},
                             .points = {{0.0F, 0.0F}, {16.0F, -16.0F}, {16.2F, 0.0F}}};
    const TiledObject whole{.position = {0.0F, 0.0F}, .size = {16.0F, 16.0F}};
    const TiledObject coin{
        .shape = TiledObjectShape::Ellipse, .position = {4.0F, 4.0F}, .size = {8.0F, 8.0F}};
    assets::TiledTileset source = twoRowMap().tilesets[0];
    source.tiles = {
        {.id = 0, .collision = {lowerHalf}},
        {.id = 1, .collision = {rising}},
        // The properties win: a whole tile drawn, but not solid; a round coin, but a full tile.
        {.id = 2, .properties = {{{.name = "solid", .value = false}}}, .collision = {whole}},
        {.id = 3, .properties = {{{.name = "shape", .value = std::string("full")}}}, .collision = {coin}},
    };
    const Result<Tileset> tileset = tilesetFromTiled(source, registry);
    REQUIRE(tileset.has_value());
    CHECK(tileset->collision(1) == TileCollision{.solid = true, .shape = TileShape::HalfBottom});
    CHECK(tileset->collision(2) == TileCollision{.solid = true, .shape = TileShape::Slope});
    CHECK_FALSE(tileset->collision(3).solid);
    CHECK(tileset->collision(4) == TileCollision{.solid = true, .shape = TileShape::Full});

    // An outline of no tile shape on a solid tile is not guessed at.
    source.tiles[3].properties = {};
    const Result<Tileset> round = tilesetFromTiled(source, registry);
    REQUIRE_FALSE(round.has_value());
    CHECK(round.error().code == ErrorCode::Unsupported);
    CHECK_THAT(
        round.error().message,
        ContainsSubstring("Tileset 'terrain', tile 3: its collision is not the outline of a tile shape"));
}

TEST_CASE("Tiled in a scene: the frames of an animated tile become its tileset's animation",
          "[scene][tiled][animation]") {
    assets::TiledTileset tileset{.firstGid = 1, .name = "water", .tileCount = 4};
    // Tile 0 shows tiles 0, 1 and 2 (indices from 0) for a tenth of a second each, and is solid; tile 2 only
    // has a frame of its own.
    tileset.tiles.push_back({.id = 0,
                             .properties = {{{.name = "solid", .value = true}}},
                             .animation = {{.tileId = 0, .seconds = 0.1F},
                                           {.tileId = 1, .seconds = 0.1F},
                                           {.tileId = 2, .seconds = 0.1F}}});
    tileset.tiles.push_back({.id = 2, .animation = {{.tileId = 3, .seconds = 0.5F}}});
    test::MemoryFileSystem files;
    const std::vector<u8> texels(usize{64} * 16 * 4, 200);
    files.addFile("/game/assets/water.png", test::writePng(64, 16, test::PngColor::Rgba, texels));
    assets::MountTable mounts{files};
    REQUIRE(mounts.mount("assets", "/game/assets"));
    const std::unique_ptr<rhi::null::NullDevice> device = rhi::null::createHeadlessDevice({});
    assets::AssetRegistry registry{{.mounts = &mounts}};
    REQUIRE(renderer::registerAssetLoaders(registry, *device));
    tileset.image = "assets://water.png";
    tileset.tileSize = {16, 16};
    tileset.imageSize = {64, 16};
    tileset.columns = 4;
    const Result<Tileset> converted = tilesetFromTiled(tileset, registry, 16.0F);
    REQUIRE(converted.has_value());
    CHECK(converted->hasAnimations());
    CHECK(converted->isSolid(1));
    CHECK(converted->properties(1).animation == std::vector<TileFrame>{{.tile = 1, .seconds = 0.1F},
                                                                       {.tile = 2, .seconds = 0.1F},
                                                                       {.tile = 3, .seconds = 0.1F}});
    CHECK(converted->shown(1, 0.25) == 3);
    CHECK_FALSE(converted->isSolid(3));
    CHECK(converted->shown(3, 0.0) == 4);
}
