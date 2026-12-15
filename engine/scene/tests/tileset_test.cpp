// Tileset: tile ids to sprite sheet regions and tile properties.

#include <teserra/scene/tileset.hpp>

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/result.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/renderer/sprite_sheet.hpp>
#include <teserra/rhi_null/null_device.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/test/assert.hpp>

#include <catch2/catch_test_macros.hpp>

#include <format>
#include <functional>
#include <memory>
#include <vector>

using namespace teserra;
using namespace teserra::scene;

namespace {

struct TextureFixture {
    std::unique_ptr<rhi::null::NullDevice> device = rhi::null::createHeadlessDevice({});
    assets::AssetRegistry registry;

    assets::Asset<renderer::Texture> texture(UVec2 size) {
        return registry.load<renderer::Texture>("game://tiles", [&]() -> Result<renderer::Texture> {
            TESERRA_TRY_ASSIGN(const rhi::TextureHandle handle,
                               device->createTexture({.width = size.x, .height = size.y}));
            return renderer::Texture(*device, handle, size);
        });
    }
};

} // namespace

TEST_CASE("Tileset: a grid tileset maps tile ids to cells, counting from 1", "[scene][tilemap]") {
    TextureFixture fixture;
    const Result<Tileset> made =
        Tileset::grid(fixture.texture({64, 32}), {.cellSize = {16, 16}}, {{}, {.solid = true}, {}});
    REQUIRE(made.has_value());
    const Tileset& tileset = made.value();
    CHECK(tileset.tileCount() == 8);
    CHECK_FALSE(tileset.contains(kNoTile));
    CHECK(tileset.contains(1));
    CHECK(tileset.contains(8));
    CHECK_FALSE(tileset.contains(9));

    CHECK(tileset.uv(1) == renderer::UvRect{.min = {0.0F, 0.0F}, .max = {0.25F, 0.5F}});
    CHECK(tileset.uv(2) == renderer::UvRect{.min = {0.25F, 0.0F}, .max = {0.5F, 0.5F}});
    CHECK(tileset.uv(5) == renderer::UvRect{.min = {0.0F, 0.5F}, .max = {0.25F, 1.0F}}); // second row
    CHECK(tileset.sheet().regions().size() == 8);
}

TEST_CASE("Tileset: properties default for empty, unknown and unlisted tiles", "[scene][tilemap]") {
    TextureFixture fixture;
    const Tileset tileset =
        Tileset::grid(fixture.texture({32, 16}), {.cellSize = {16, 16}}, {{.solid = true}}).value();
    CHECK(tileset.isSolid(1));
    CHECK_FALSE(tileset.isSolid(2)); // no properties given
    CHECK_FALSE(tileset.isSolid(kNoTile));
    CHECK_FALSE(tileset.isSolid(99));
    CHECK(tileset.properties(99) == TileProperties{});
}

TEST_CASE("Tileset: errors", "[scene][tilemap]") {
    TextureFixture fixture;
    const assets::Asset<renderer::Texture> texture = fixture.texture({32, 16});

    const Result<Tileset> tooMany =
        Tileset::grid(texture, {.cellSize = {16, 16}}, std::vector<TileProperties>(3));
    REQUIRE_FALSE(tooMany.has_value());
    CHECK(tooMany.error().code == ErrorCode::InvalidArgument);

    const Result<Tileset> zeroCells = Tileset::grid(texture, {.cellSize = {0, 16}});
    REQUIRE_FALSE(zeroCells.has_value());
    CHECK(zeroCells.error().code == ErrorCode::InvalidArgument);
}

#if TESERRA_ENABLE_ASSERTS

TEST_CASE("Tileset: uv() asserts for tiles it does not have", "[scene][tilemap][validation]") {
    TextureFixture fixture;
    const Tileset tileset = Tileset::grid(fixture.texture({32, 16}), {.cellSize = {16, 16}}).value();
    CHECK(test::requireAssert([&] { static_cast<void>(tileset.uv(kNoTile)); }).message() ==
          "Tile 0 is not in a tileset of 2 tiles");
    CHECK(test::requireAssert([&] { static_cast<void>(tileset.uv(3)); }).message() ==
          "Tile 3 is not in a tileset of 2 tiles");
}

#endif

TEST_CASE("Tileset: solid tile queries", "[scene][tilemap]") {
    TextureFixture fixture;
    const Tileset tileset =
        Tileset::grid(fixture.texture({32, 16}), {.cellSize = {16, 16}}, {{}, {.solid = true}}).value();
    Tilemap map{.tileSize = {1.0F, 1.0F}, .layers = {}};
    TilemapLayer& layer = map.addLayer("ground");
    layer.setTile({-1, 0}, 1); // not solid
    layer.setTile({0, 0}, 2);  // solid
    const TilemapQuery query(map, Mat4{1.0F});

    CHECK(isSolidAt(query, layer, tileset, {0.5F, 0.5F, 0.0F}));
    CHECK_FALSE(isSolidAt(query, layer, tileset, {-0.5F, 0.5F, 0.0F}));
    CHECK_FALSE(isSolidAt(query, layer, tileset, {5.0F, 5.0F, 0.0F}));

    const auto box = [](f32 minX, f32 maxX) {
        return Aabb{.min = {minX, 0.2F, 0.0F}, .max = {maxX, 0.8F, 0.0F}};
    };
    CHECK(overlapsSolid(query, layer, tileset, box(-0.5F, 0.1F)));
    CHECK_FALSE(overlapsSolid(query, layer, tileset, box(-0.9F, 0.0F))); // touches the solid tile's edge
    CHECK_FALSE(overlapsSolid(query, layer, tileset, box(1.0F, 3.0F)));
}

namespace {

// A level with a map entity at (10, 0): tiles (0, 0) and (2, 0) of layer "walls" are solid, the rest open.
struct MoveFixture {
    explicit MoveFixture(bool withRenderer = true) {
        tileset = textures.registry.load<Tileset>("game://tileset", [&] {
            return Tileset::grid(textures.texture({32, 16}), {.cellSize = {16, 16}}, {{}, {.solid = true}});
        });
        Tilemap tiles{.tileSize = {1.0F, 1.0F}, .layers = {}};
        TilemapLayer& walls = tiles.addLayer("walls");
        walls.setTile({0, 0}, 2);
        walls.setTile({1, 0}, 1);
        walls.setTile({2, 0}, 2);
        map = level.spawn();
        level.add<Transform>(map, Transform{.position = {10.0F, 0.0F, 0.0F}});
        level.add<Tilemap>(map, std::move(tiles));
        if (withRenderer) {
            level.add<TilemapRenderer>(map, TilemapRenderer{.tileset = tileset});
        }
        level.run(ecs::Phase::PostUpdate); // the map's GlobalTransform
    }

    // Runs `body` as an Update system with the access moveInTilemap() needs.
    void inSystem(std::function<void(ecs::SystemContext&)> body) {
        level.systems()
            .add(ecs::Phase::Update, "move", [body = std::move(body)](ecs::SystemContext& ctx) { body(ctx); })
            .reads<Tilemap>()
            .reads<TilemapRenderer>()
            .reads<GlobalTransform>();
        level.run(ecs::Phase::Update);
    }

    TextureFixture textures;
    assets::Asset<Tileset> tileset;
    Scene level{"level"};
    ecs::Entity map{};
};

// A 0.5 x 0.5 box centered at (x, 0.5).
Aabb boxAt(f32 x) {
    return {.min = {x - 0.25F, 0.25F, 0.0F}, .max = {x + 0.25F, 0.75F, 0.0F}};
}

} // namespace

TEST_CASE("moveInTilemap: moves a box against a map's solid tiles in one call", "[scene][tilemap]") {
    MoveFixture fixture;
    fixture.inSystem([&](ecs::SystemContext& ctx) {
        // From the open tile (1, 0), at world x = 11.5, to the right: stopped flush at the wall at x = 12.
        const MoveResult right = moveInTilemap(ctx, fixture.map, "walls", boxAt(11.5F), {2.0F, 0.0F});
        CHECK(right.moved.x == 0.25F);
        CHECK(right.hitX);
        CHECK_FALSE(right.hitY);
        // Up is open.
        const MoveResult up = moveInTilemap(ctx, fixture.map, "walls", boxAt(11.5F), {0.0F, 3.0F});
        CHECK(up.moved.y == 3.0F);
        CHECK_FALSE(up.hitY);
        // With another tileset, where nothing is solid.
        const Tileset nothingSolid =
            Tileset::grid(fixture.tileset.get().sheet().texture(), {.cellSize = {16, 16}}).value();
        const MoveResult through =
            moveInTilemap(ctx, fixture.map, "walls", nothingSolid, boxAt(11.5F), {2.0F, 0.0F});
        CHECK(through.moved.x == 2.0F);
    });
}

TEST_CASE("moveInTilemap: a missing map moves freely; misuse asserts", "[scene][tilemap][validation]") {
    SECTION("a destroyed map") {
        MoveFixture fixture;
        fixture.level.world().destroy(fixture.map);
        fixture.inSystem([&](ecs::SystemContext& ctx) {
            const MoveResult moved = moveInTilemap(ctx, fixture.map, "walls", boxAt(11.5F), {2.0F, 0.0F});
            CHECK(moved.moved.x == 2.0F);
            CHECK_FALSE(moved.hitX);
        });
    }
#if TESERRA_ENABLE_ASSERTS
    SECTION("a misspelled layer") {
        MoveFixture fixture;
        fixture.inSystem([&](ecs::SystemContext& ctx) {
            CHECK(test::requireAssert([&] {
                      static_cast<void>(moveInTilemap(ctx, fixture.map, "wals", boxAt(11.5F), {1.0F, 0.0F}));
                  }).message() ==
                  std::format("moveInTilemap: the tilemap of entity {} has no layer 'wals'", fixture.map));
        });
    }
    SECTION("no tileset to take") {
        MoveFixture fixture(false);
        fixture.inSystem([&](ecs::SystemContext& ctx) {
            REQUIRE_ASSERTS(
                static_cast<void>(moveInTilemap(ctx, fixture.map, "walls", boxAt(11.5F), {1.0F, 0.0F})));
            // With the tileset given, it works.
            CHECK(moveInTilemap(ctx, fixture.map, "walls", fixture.tileset.get(), boxAt(11.5F), {2.0F, 0.0F})
                      .hitX);
        });
    }
#endif
}

TEST_CASE("Tileset: an animated tile shows its frames in order and starts over",
          "[scene][tilemap][animation]") {
    TextureFixture fixture;
    // Four tiles; tile 1 is water that cycles 2, 3, 4 for 0.5, 0.25 and 0.25 seconds; tile 2 stays.
    const Tileset tileset = Tileset::grid(fixture.texture({64, 16}), {.cellSize = {16, 16}},
                                          {{.animation = {{.tile = 2, .seconds = 0.5F},
                                                          {.tile = 3, .seconds = 0.25F},
                                                          {.tile = 4, .seconds = 0.25F}}}})
                                .value();
    CHECK(tileset.hasAnimations());
    CHECK(tileset.isAnimated(1));
    CHECK_FALSE(tileset.isAnimated(2));
    CHECK(tileset.shown(1, 0.0) == 2);
    CHECK(tileset.shown(1, 0.49) == 2);
    CHECK(tileset.shown(1, 0.5) == 3);
    CHECK(tileset.shown(1, 0.8) == 4);
    CHECK(tileset.shown(1, 1.0) == 2); // from the first again
    CHECK(tileset.shown(1, 2.6) == 3);
    CHECK(tileset.shown(1, -1.0) == 2); // before the start counts as the start
    CHECK(tileset.shown(2, 0.7) == 2);  // a tile that does not move
    CHECK(tileset.shown(kNoTile, 0.7) == kNoTile);
    // The flip flags of the tile stay on the frame.
    CHECK(tileset.shown(1 | kTileFlipX, 0.6) == (3 | kTileFlipX));
    CHECK(tileset.isAnimated(1 | kTileFlipY));
    // Its other properties are the tile's own.
    CHECK_FALSE(tileset.isSolid(1));
}

TEST_CASE("Tileset: the animation phase changes only when a frame does", "[scene][tilemap][animation]") {
    TextureFixture fixture;
    const Tileset moving =
        Tileset::grid(fixture.texture({64, 16}), {.cellSize = {16, 16}},
                      {{.animation = {{.tile = 2, .seconds = 0.5F}, {.tile = 3, .seconds = 0.5F}}},
                       {},
                       {.animation = {{.tile = 4, .seconds = 0.3F}, {.tile = 3, .seconds = 0.3F}}}})
            .value();
    const Tileset still = Tileset::grid(fixture.texture({64, 16}), {.cellSize = {16, 16}}).value();
    CHECK(still.animationPhase(1.0) == 0);
    CHECK_FALSE(still.hasAnimations());
    CHECK(moving.animationPhase(0.0) == moving.animationPhase(0.29));
    CHECK(moving.animationPhase(0.29) != moving.animationPhase(0.31)); // tile 3's second frame
    CHECK(moving.animationPhase(0.31) != moving.animationPhase(0.51)); // tile 1's
    CHECK(moving.animationPhase(0.0) == moving.animationPhase(2.0));   // both back at their first frame
}

TEST_CASE("Tileset: frames of tiles it does not have, or of no time, are left out",
          "[scene][tilemap][animation]") {
    TextureFixture fixture;
    const Tileset tileset =
        Tileset::grid(fixture.texture({32, 16}), {.cellSize = {16, 16}},
                      {{.animation = {{.tile = 9, .seconds = 1.0F}, {.tile = 2, .seconds = 0.0F}}}})
            .value();
    CHECK_FALSE(tileset.hasAnimations());
    CHECK(tileset.shown(1, 3.0) == 1);
}
