// Tilemap extraction: chunks in view become TilemapChunkDrawItems with meshes from the ChunkMeshCache; only
// dirty, missing or moved chunks rebuild; chunks outside every view are culled; and a steady-state Extract
// allocates nothing.

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/result.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/renderer/chunk_mesh_cache.hpp>
#include <teserra/rhi_null/null_device.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/render_extraction.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/tilemap.hpp>
#include <teserra/scene/tileset.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/test/allocation_counter.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstring>
#include <limits>
#include <memory>
#include <vector>

using namespace teserra;
using namespace teserra::scene;

namespace {

// A scene with a camera at the origin showing x in [-10, 10] and y in [-5, 5] (200 x 100 target), a tileset
// of two 16x16 tiles, and a chunk mesh cache on the null device.
struct TilemapScene {
    TilemapScene() {
        const assets::Asset<renderer::Texture> texture =
            registry.load<renderer::Texture>("game://tiles", [&]() -> Result<renderer::Texture> {
                TESERRA_TRY_ASSIGN(const rhi::TextureHandle handle,
                                   device->createTexture({.width = 32, .height = 16}));
                return renderer::Texture(*device, handle, {32, 16});
            });
        tileset = registry.load<Tileset>("game://tileset",
                                         [&] { return Tileset::grid(texture, {.cellSize = {16, 16}}); });
        const ecs::Entity camera = level.spawn();
        level.add<Transform>(camera);
        level.add<Camera>(camera, Camera{.projection = Orthographic{.height = 10.0F}});
        extraction().chunkMeshes = &cache;
    }

    RenderExtraction& extraction() { return level.world().resource<RenderExtraction>(); }

    ecs::Entity addMap(Tilemap map, TilemapRenderer renderer = {}, Vec3 position = Vec3{0.0F}) {
        const ecs::Entity entity = level.spawn();
        level.add<Transform>(entity, Transform{.position = position});
        level.add<Tilemap>(entity, std::move(map));
        renderer.tileset = tileset;
        level.add<TilemapRenderer>(entity, renderer);
        return entity;
    }

    RenderExtraction& extract() {
        RenderExtraction& result = extraction();
        result.targetSize = {200U, 100U};
        level.run(ecs::Phase::PostUpdate);
        level.run(ecs::Phase::Extract);
        return result;
    }

    std::unique_ptr<rhi::null::NullDevice> device = rhi::null::createHeadlessDevice({});
    assets::AssetRegistry registry;
    assets::Asset<Tileset> tileset;
    renderer::ChunkMeshCache cache{*device};
    Scene level{"level"};
};

// Tiles in the four chunks around the origin, one per chunk, and one far away in chunk (10, 10).
Tilemap fourChunks() {
    Tilemap map{.tileSize = {1.0F, 1.0F}};
    TilemapLayer& ground = map.addLayer("ground");
    ground.setTile({0, 0}, 1);
    ground.setTile({-1, 0}, 2);
    ground.setTile({0, -1}, 1);
    ground.setTile({-1, -1}, 2);
    ground.setTile({330, 330}, 1);
    return map;
}

} // namespace

TEST_CASE("Tilemap extraction: chunks in view are drawn, the rest culled", "[scene][render][tilemap]") {
    TilemapScene scene;
    const ecs::Entity map = scene.addMap(fourChunks(), {.layer = 3});

    const RenderExtraction& extraction = scene.extract();
    REQUIRE(extraction.packet.tilemapChunks.size() == 4);
    for (const renderer::TilemapChunkDrawItem& chunk : extraction.packet.tilemapChunks) {
        CHECK(chunk.quadCount == 1);
        CHECK(chunk.layer == 3);
        CHECK(chunk.texture == scene.tileset.get().sheet().texture().get().handle());
        CHECK_FALSE(chunk.vertexBuffer.isNull());
    }
    CHECK(extraction.culledChunks == 1);
    CHECK(extraction.builtChunks == 4);
    // Built chunks are clean; the culled one stays dirty until it is seen.
    const TilemapLayer& ground = scene.level.world().get<Tilemap>(map).layers[0];
    CHECK(ground.dirtyChunkCount() == 1);
    CHECK(ground.chunk({10, 10})->dirty);
    CHECK(ecs::componentName<TilemapRenderer>() == "TilemapRenderer");
}

TEST_CASE("Tilemap extraction: only dirty chunks rebuild", "[scene][render][tilemap]") {
    TilemapScene scene;
    const ecs::Entity map = scene.addMap(fourChunks());
    static_cast<void>(scene.extract());
    CHECK(scene.cache.buildCount() == 4);

    CHECK(scene.extract().builtChunks == 0); // nothing changed
    CHECK(scene.extract().packet.tilemapChunks.size() == 4);

    scene.level.world().get<Tilemap>(map).layers[0].setTile({5, 3}, 2); // chunk (0, 0)
    const RenderExtraction& edited = scene.extract();
    CHECK(edited.builtChunks == 1);
    CHECK(scene.cache.buildCount() == 5);
    usize quads = 0;
    for (const renderer::TilemapChunkDrawItem& chunk : edited.packet.tilemapChunks) {
        quads += chunk.quadCount;
    }
    CHECK(quads == 5);

    scene.level.world().get<Tilemap>(map).layers[0].setTile({5, 3}, 2); // the same value: nothing to do
    CHECK(scene.extract().builtChunks == 0);
}

TEST_CASE("Tilemap extraction: moving or tinting the map rebuilds its chunks", "[scene][render][tilemap]") {
    TilemapScene scene;
    const ecs::Entity map = scene.addMap(fourChunks());
    static_cast<void>(scene.extract());

    scene.level.world().get<Transform>(map).position.x = 0.5F;
    CHECK(scene.extract().builtChunks == 4);
    CHECK(scene.extract().builtChunks == 0);

    scene.level.world().get<TilemapRenderer>(map).tint.g = 0.5F;
    CHECK(scene.extract().builtChunks == 4);
}

TEST_CASE("Tilemap extraction: PixelSnap places the map on whole art pixels", "[scene][render][tilemap]") {
    TilemapScene scene;
    scene.level.world().insertResource<PixelSnap>(PixelSnap{.pixelsPerUnit = 16.0F});
    Tilemap tiles{.tileSize = {1.0F, 1.0F}};
    tiles.addLayer("ground").setTile({0, 0}, 1);
    const ecs::Entity map = scene.addMap(std::move(tiles), {}, {1.02F, -0.02F, 0.0F});

    const RenderExtraction& extraction = scene.extract();
    REQUIRE(extraction.packet.tilemapChunks.size() == 1);
    std::array<renderer::SpriteVertex, 4> vertices{};
    const std::span<const std::byte> bytes =
        scene.device->bufferData(extraction.packet.tilemapChunks[0].vertexBuffer);
    REQUIRE(bytes.size() >= sizeof(vertices));
    std::memcpy(vertices.data(), bytes.data(), sizeof(vertices));
    CHECK(vertices[1].position.x == Catch::Approx(1.0F)); // 16.32 px -> 16 px
    CHECK(vertices[1].position.y == Catch::Approx(0.0F)); // -0.32 px -> 0 px

    // A move smaller than half an art pixel lands on the same pixel: nothing rebuilds.
    scene.level.world().get<Transform>(map).position.x = 1.01F; // 16.16 px -> 16 px
    CHECK(scene.extract().builtChunks == 0);
}

TEST_CASE("Tilemap extraction: layers, spacing, visibility and no cache", "[scene][render][tilemap]") {
    TilemapScene scene;
    Tilemap tiles{.tileSize = {1.0F, 1.0F}};
    tiles.addLayer("ground").setTile({0, 0}, 1);
    tiles.addLayer("empty");
    tiles.addLayer("decor").setTile({1, 1}, 2);
    const ecs::Entity map = scene.addMap(std::move(tiles), {.layer = -5, .layerSpacing = 10});

    std::vector<i16> layers;
    for (const renderer::TilemapChunkDrawItem& chunk : scene.extract().packet.tilemapChunks) {
        layers.push_back(chunk.layer);
    }
    CHECK(layers == std::vector<i16>{-5, 15});

    scene.level.world().get<TilemapRenderer>(map).visible = false;
    CHECK(scene.extract().packet.tilemapChunks.empty());
    scene.level.world().get<TilemapRenderer>(map).visible = true;

    scene.extraction().chunkMeshes = nullptr;
    CHECK(scene.extract().packet.tilemapChunks.empty());
}

TEST_CASE("Tilemap extraction: chunk vertices are tile quads with inset UVs", "[scene][render][tilemap]") {
    TilemapScene scene;
    Tilemap tiles{.tileSize = {2.0F, 1.0F}};
    tiles.addLayer("ground").setTile({-1, 0}, 2); // the right half of the 32x16 texture
    static_cast<void>(scene.addMap(std::move(tiles), {}, {1.0F, 0.0F, 0.0F}));

    const RenderExtraction& extraction = scene.extract();
    REQUIRE(extraction.packet.tilemapChunks.size() == 1);
    const std::span<const std::byte> bytes =
        scene.device->bufferData(extraction.packet.tilemapChunks[0].vertexBuffer);
    std::array<renderer::SpriteVertex, 4> vertices{};
    REQUIRE(bytes.size() >= sizeof(vertices));
    std::memcpy(vertices.data(), bytes.data(), sizeof(vertices));

    // Tile (-1, 0) covers x in [-2, 0] and y in [0, 1] locally, moved right by 1.
    CHECK(vertices[0].position == Vec3{-1.0F, 1.0F, 0.0F}); // top-left
    CHECK(vertices[1].position == Vec3{-1.0F, 0.0F, 0.0F}); // bottom-left
    CHECK(vertices[2].position == Vec3{1.0F, 0.0F, 0.0F});  // bottom-right
    CHECK(vertices[3].position == Vec3{1.0F, 1.0F, 0.0F});  // top-right
    const f32 insetU = 1.0F / 64.0F / 32.0F;
    const f32 insetV = 1.0F / 64.0F / 16.0F;
    CHECK(vertices[0].uv.x == Catch::Approx(0.5F + insetU));
    CHECK(vertices[0].uv.y == Catch::Approx(insetV));
    CHECK(vertices[2].uv.x == Catch::Approx(1.0F - insetU));
    CHECK(vertices[2].uv.y == Catch::Approx(1.0F - insetV));
    CHECK(vertices[0].color == std::array<u8, 4>{255, 255, 255, 255});
}

TEST_CASE("Tilemap extraction: a steady-state Extract of a 256x256, 3-layer map allocates nothing",
          "[scene][render][tilemap][allocation]") {
    TilemapScene scene;
    Tilemap tiles{.tileSize = {1.0F, 1.0F}};
    for (const char* name : {"ground", "walls", "decor"}) {
        TilemapLayer& layer = tiles.addLayer(name);
        for (i32 y = -128; y < 128; ++y) {
            for (i32 x = -128; x < 128; ++x) {
                layer.setTile({x, y}, static_cast<TileId>(((x + y) & 1) + 1));
            }
        }
    }
    static_cast<void>(scene.addMap(std::move(tiles)));
    static_cast<void>(scene.extract()); // builds the chunks in view

    usize chunks = 0;
    usize culled = 0;
    u64 allocations = 0;
    {
        const test::AllocationCounter counter;
        const RenderExtraction& extraction = scene.extract();
        chunks = extraction.packet.tilemapChunks.size();
        culled = extraction.culledChunks;
        allocations = counter.count();
    }
    CHECK(allocations == 0);
    CHECK(chunks == 12); // the four chunks around the origin, in three layers
    CHECK(culled == (64 * 3) - 12);
}

TEST_CASE("Tilemap extraction: flip flags turn the UVs of a tile's quad", "[scene][render][tilemap][flip]") {
    TilemapScene scene;
    Tilemap tiles{.tileSize = {1.0F, 1.0F}};
    TilemapLayer& layer = tiles.addLayer("ground");
    layer.setTile({0, 0}, 2);
    layer.setTile({1, 0}, 2 | kTileFlipX);
    static_cast<void>(scene.addMap(std::move(tiles)));

    const RenderExtraction& extraction = scene.extract();
    REQUIRE(extraction.packet.tilemapChunks.size() == 1);
    const std::span<const std::byte> bytes =
        scene.device->bufferData(extraction.packet.tilemapChunks[0].vertexBuffer);
    std::array<renderer::SpriteVertex, 8> vertices{};
    REQUIRE(bytes.size() >= sizeof(vertices));
    std::memcpy(vertices.data(), bytes.data(), sizeof(vertices));

    // The plain tile (the right half of the sheet): its top-left corner shows the art's top-left.
    const f32 insetU = 1.0F / 64.0F / 32.0F;
    CHECK(vertices[0].uv.x == Catch::Approx(0.5F + insetU));
    CHECK(vertices[3].uv.x == Catch::Approx(1.0F - insetU));
    // The mirrored tile has the same corners' UVs swapped in x: its left shows the art's right.
    CHECK(vertices[4].uv.x == Catch::Approx(1.0F - insetU));
    CHECK(vertices[7].uv.x == Catch::Approx(0.5F + insetU));
    CHECK(vertices[4].uv.y == vertices[0].uv.y);
    // And a flipped tile is still a tile of the set.
    CHECK(scene.tileset.get().contains(2 | kTileFlipX | kTileFlipDiagonal));
    CHECK_FALSE(scene.tileset.get().contains(3 | kTileFlipX));
    CHECK_FALSE(scene.tileset.get().contains(kTileFlipX));
}

TEST_CASE("Tilemap extraction: animated tiles rebuild only the chunks that have one, when a frame changes",
          "[scene][render][tilemap][animation]") {
    TilemapScene scene;
    // The tileset of the fixture has two tiles; tile 1 shows tile 2 for a second after its own second.
    scene.tileset.edit() =
        Tileset::grid(scene.tileset.get().sheet().texture(), {.cellSize = {16, 16}},
                      {{.animation = {{.tile = 1, .seconds = 1.0F}, {.tile = 2, .seconds = 1.0F}}}})
            .value();
    Tilemap tiles{.tileSize = {1.0F, 1.0F}};
    TilemapLayer& layer = tiles.addLayer("ground");
    layer.setTile({0, 0}, 1);  // chunk (0, 0): animated
    layer.setTile({-1, 0}, 2); // chunk (-1, 0): a plain tile
    static_cast<void>(scene.addMap(std::move(tiles)));

    // How many of the two chunks start with a quad from the left half of the sheet (tile 1), whatever the
    // order the layer lists them in.
    const auto onTheLeft = [&](const RenderExtraction& extraction) {
        usize left = 0;
        for (const renderer::TilemapChunkDrawItem& chunk : extraction.packet.tilemapChunks) {
            const std::span<const std::byte> bytes = scene.device->bufferData(chunk.vertexBuffer);
            renderer::SpriteVertex vertex{};
            std::memcpy(&vertex, bytes.data(), sizeof(vertex));
            left += vertex.uv.x < 0.25F ? 1U : 0U;
        }
        return left;
    };
    const RenderExtraction& first = scene.extract();
    REQUIRE(first.packet.tilemapChunks.size() == 2);
    CHECK(scene.cache.buildCount() == 2);
    CHECK(onTheLeft(first) == 1); // the animated tile shows tile 1, the plain one is tile 2

    // The frame has not changed: nothing rebuilds.
    scene.level.time().advance(0.4F, 0.1F);
    CHECK(scene.extract().builtChunks == 0);

    // A second in, tile 1 shows tile 2: only the chunk with the animated tile rebuilds.
    scene.level.time().advance(0.7F, 0.1F);
    const RenderExtraction& later = scene.extract();
    CHECK(later.builtChunks == 1);
    CHECK(scene.cache.buildCount() == 3);
    CHECK(onTheLeft(later) == 0);
    // And it settles again until the next frame.
    CHECK(scene.extract().builtChunks == 0);
    scene.level.time().advance(1.0F, 0.1F); // two seconds in: back to tile 1
    const RenderExtraction& again = scene.extract();
    CHECK(again.builtChunks == 1);
    CHECK(onTheLeft(again) == 1);
}

// ---- Grids (ADR-0041)
// --------------------------------------------------------------------------------------

namespace {

// The bottom-left corner of each quad of the item's mesh part, in draw order.
std::vector<Vec3> quadCorners(const TilemapScene& scene, const renderer::TilemapChunkDrawItem& item) {
    const std::span<const std::byte> bytes = scene.device->bufferData(item.vertexBuffer);
    std::vector<Vec3> corners;
    for (u32 quad = item.firstQuad; quad < item.firstQuad + item.quadCount; ++quad) {
        renderer::SpriteVertex vertex{};
        const usize at = ((usize{quad} * 4) + 1) * sizeof(vertex); // corner 1: bottom-left
        REQUIRE(bytes.size() >= at + sizeof(vertex));
        std::memcpy(&vertex, bytes.data() + at, sizeof(vertex));
        corners.push_back(vertex.position);
    }
    return corners;
}

} // namespace

TEST_CASE("Tilemap extraction: tiles draw back to front, the highest box first", "[scene][render][tilemap]") {
    TilemapScene scene;
    Tilemap tiles{.tileSize = {2.0F, 1.0F}, .grid = {.orientation = TileOrientation::Isometric}};
    TilemapLayer& ground = tiles.addLayer("ground");
    ground.setTile({1, 0}, 1); // box at (1, -0.5): in front
    ground.setTile({0, 0}, 1); // box at (0, 0)
    ground.setTile({0, 1}, 1); // box at (1, 0.5): furthest back
    ground.setTile({1, 1}, 1); // box at (2, 0): beside (0, 0), to its right
    static_cast<void>(scene.addMap(std::move(tiles)));

    const RenderExtraction& extraction = scene.extract();
    REQUIRE(extraction.packet.tilemapChunks.size() == 1);
    CHECK(quadCorners(scene, extraction.packet.tilemapChunks[0]) ==
          std::vector<Vec3>{{1.0F, 0.5F, 0.0F}, {0.0F, 0.0F, 0.0F}, {2.0F, 0.0F, 0.0F}, {1.0F, -0.5F, 0.0F}});
}

TEST_CASE("Tilemap extraction: a tile's art is drawn at the map's art size and offset",
          "[scene][render][tilemap]") {
    TilemapScene scene;
    Tilemap tiles{.tileSize = {2.0F, 1.0F},
                  .grid = {.orientation = TileOrientation::Isometric},
                  .artSize = {2.0F, 3.0F},
                  .artOffset = {0.5F, 0.25F}};
    tiles.addLayer("ground").setTile({1, 0}, 1);
    static_cast<void>(scene.addMap(std::move(tiles)));

    const RenderExtraction& extraction = scene.extract();
    REQUIRE(extraction.packet.tilemapChunks.size() == 1);
    const std::span<const std::byte> bytes =
        scene.device->bufferData(extraction.packet.tilemapChunks[0].vertexBuffer);
    std::array<renderer::SpriteVertex, 4> vertices{};
    REQUIRE(bytes.size() >= sizeof(vertices));
    std::memcpy(vertices.data(), bytes.data(), sizeof(vertices));
    CHECK(vertices[1].position == Vec3{1.5F, -0.25F, 0.0F}); // bottom-left: the box's, moved
    CHECK(vertices[3].position == Vec3{3.5F, 2.75F, 0.0F});  // top-right: art size above it
}

TEST_CASE("Tilemap extraction: an isometric map's chunks draw from the top of the diamond",
          "[scene][render][tilemap]") {
    TilemapScene scene;
    Tilemap tiles{.tileSize = {0.25F, 0.125F}, .grid = {.orientation = TileOrientation::Isometric}};
    TilemapLayer& ground = tiles.addLayer("ground");
    ground.setTile({0, 0}, 1);  // chunk (0, 0), in front
    ground.setTile({0, 32}, 1); // chunk (0, 1), behind it: its box is at (4, 2)
    static_cast<void>(scene.addMap(std::move(tiles)));

    const RenderExtraction& extraction = scene.extract();
    REQUIRE(extraction.packet.tilemapChunks.size() == 2);
    CHECK(quadCorners(scene, extraction.packet.tilemapChunks[0]) == std::vector<Vec3>{{4.0F, 2.0F, 0.0F}});
    CHECK(quadCorners(scene, extraction.packet.tilemapChunks[1]) == std::vector<Vec3>{{0.0F, 0.0F, 0.0F}});
}

TEST_CASE("Tilemap extraction: a hexagonal map's chunks side by side draw a row at a time",
          "[scene][render][tilemap]") {
    TilemapScene scene;
    Tilemap tiles{.tileSize = {0.25F, 0.25F},
                  .grid = {.orientation = TileOrientation::Hexagonal, .hexSideLength = 0.125F}};
    TilemapLayer& ground = tiles.addLayer("ground");
    // Row 1 is moved right by half a tile, so (31, 1) reaches over (32, 0) and under (32, 2).
    for (const IVec2 coord : {IVec2{30, 0}, IVec2{31, 1}, IVec2{32, 0}, IVec2{32, 1}, IVec2{32, 2}}) {
        ground.setTile(coord, 1);
    }
    static_cast<void>(scene.addMap(std::move(tiles)));

    const RenderExtraction& extraction = scene.extract();
    const std::vector<renderer::TilemapChunkDrawItem>& items = extraction.packet.tilemapChunks;
    // Row 2 of chunk (1, 0); row 1 of each chunk; row 0 of each chunk.
    REQUIRE(items.size() == 5);
    const rhi::BufferHandle left = items[1].vertexBuffer;
    const rhi::BufferHandle right = items[0].vertexBuffer;
    CHECK(left != right);
    CHECK(quadCorners(scene, items[0]) == std::vector<Vec3>{{8.0F, 0.375F, 0.0F}});    // (32, 2)
    CHECK(quadCorners(scene, items[1]) == std::vector<Vec3>{{7.875F, 0.1875F, 0.0F}}); // (31, 1)
    CHECK(quadCorners(scene, items[2]) == std::vector<Vec3>{{8.125F, 0.1875F, 0.0F}}); // (32, 1)
    CHECK(quadCorners(scene, items[3]) == std::vector<Vec3>{{7.5F, 0.0F, 0.0F}});      // (30, 0)
    CHECK(quadCorners(scene, items[4]) == std::vector<Vec3>{{8.0F, 0.0F, 0.0F}});      // (32, 0)
    CHECK(items[2].vertexBuffer == right);
    CHECK(items[3].vertexBuffer == left);
    CHECK(items[4].vertexBuffer == right);
}

TEST_CASE("Tilemap extraction: one chunk of a hexagonal row draws whole", "[scene][render][tilemap]") {
    TilemapScene scene;
    Tilemap tiles{.tileSize = {0.25F, 0.25F}, .grid = {.orientation = TileOrientation::Staggered}};
    TilemapLayer& ground = tiles.addLayer("ground");
    ground.setTile({0, 0}, 1);
    ground.setTile({0, 1}, 1);
    ground.setTile({0, 2}, 1);
    static_cast<void>(scene.addMap(std::move(tiles)));

    const RenderExtraction& extraction = scene.extract();
    REQUIRE(extraction.packet.tilemapChunks.size() == 1);
    CHECK(extraction.packet.tilemapChunks[0].firstQuad == 0);
    CHECK(extraction.packet.tilemapChunks[0].quadCount == 3);
}

TEST_CASE("Tilemap extraction: a y-sorted layer draws a part per row at the depth of its bottom edge",
          "[scene][render][tilemap][ysort]") {
    TilemapScene scene;
    Tilemap tiles{.tileSize = {1.0F, 1.0F}};
    tiles.addLayer("ground").setTile({0, 0}, 1);
    TilemapLayer& trees = tiles.addLayer("trees");
    trees.setTile({0, 0}, 2);
    trees.setTile({1, 0}, 2);
    trees.setTile({0, 2}, 2);
    trees.setTile({-1, 0}, 2); // chunk (-1, 0)
    static_cast<void>(scene.addMap(std::move(tiles), {.layer = 4, .layerSpacing = 0, .ySortLayers = 0b10},
                                   Vec3{0.0F, 0.5F, 0.0F}));

    const std::vector<renderer::TilemapChunkDrawItem> items = scene.extract().packet.tilemapChunks;
    // The ground under every sprite of its layer; then chunk (-1, 0)'s row, and chunk (0, 0)'s rows from the
    // top: (0, 2), then (0, 0) and (1, 0).
    REQUIRE(items.size() == 4);
    CHECK(items[0].sortDepth == -std::numeric_limits<f32>::infinity());
    CHECK(items[0].quadCount == 1);
    CHECK(items[1].sortDepth == -0.5F);
    CHECK(items[1].quadCount == 1);
    CHECK(items[2].sortDepth == -2.5F);
    CHECK(items[2].firstQuad == 0);
    CHECK(items[2].quadCount == 1);
    CHECK(items[3].sortDepth == -0.5F);
    CHECK(items[3].firstQuad == 1);
    CHECK(items[3].quadCount == 2);
    CHECK(items[2].vertexBuffer == items[3].vertexBuffer);
    for (const renderer::TilemapChunkDrawItem& item : items) {
        CHECK(item.layer == 4);
    }
    CHECK(quadCorners(scene, items[2]) == std::vector<Vec3>{{0.0F, 2.5F, 0.0F}});

    u64 allocations = 0;
    {
        const test::AllocationCounter counter;
        static_cast<void>(scene.extract());
        allocations = counter.count();
    }
    CHECK(allocations == 0);
}

TEST_CASE("Tilemap extraction: a sprite with a YSort takes the depth of its height",
          "[scene][render][tilemap][ysort]") {
    TilemapScene scene;
    const assets::Asset<renderer::Texture> texture = scene.tileset.get().sheet().texture();
    const auto sprite = [&](Vec3 position, f32 sortDepth) {
        const ecs::Entity entity = scene.level.spawn();
        scene.level.add<Transform>(entity, Transform{.position = position});
        scene.level.add<SpriteRenderer>(entity, SpriteRenderer{.texture = texture, .sortDepth = sortDepth});
        return entity;
    };
    const ecs::Entity hero = sprite({1.0F, 2.0F, 0.0F}, 7.0F);
    scene.level.add<YSort>(hero);
    const ecs::Entity tree = sprite({-1.0F, -1.0F, 0.0F}, 7.0F);
    scene.level.add<YSort>(tree, YSort{.offset = -0.25F});
    static_cast<void>(sprite({0.0F, 3.0F, 0.0F}, 7.0F)); // keeps its depth

    std::vector<f32> depths;
    for (const renderer::SpriteDrawItem& drawn : scene.extract().packet.sprites) {
        depths.push_back(drawn.sortDepth);
    }
    CHECK(depths == std::vector<f32>{-2.0F, 1.25F, 7.0F});
}

TEST_CASE("Tilemap extraction: chunkBounds() holds every box and art box of the chunk",
          "[scene][render][tilemap]") {
    Tilemap map{.tileSize = {2.0F, 1.0F}, .grid = {.orientation = TileOrientation::Isometric}};
    // Tiles (0..31, 0..31): x from tile (0, 0) to (31, 31), y from tile (31, 0) to (0, 31).
    CHECK(chunkBounds({0, 0}, map, Mat4{1.0F}) ==
          Aabb{.min = {0.0F, -15.5F, 0.0F}, .max = {64.0F, 16.5F, 0.0F}});
    map.artSize = {2.0F, 3.0F};
    CHECK(chunkBounds({0, 0}, map, Mat4{1.0F}).max.y == 18.5F);

    map.grid = {.orientation = TileOrientation::Staggered};
    // Odd rows are moved right by 1; rows step by 0.5.
    CHECK(chunkBounds({0, 0}, map, Mat4{1.0F}).max == Vec3{65.0F, 18.5F, 0.0F});
}
