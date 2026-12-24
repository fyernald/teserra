// Tiles as ground with the collisions of their tileset (#979).

#include <teserra/assets/asset_registry.hpp>
#include <teserra/renderer/assets.hpp>
#include <teserra/rhi_null/null_device.hpp>
#include <teserra/scene/physics.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/tilemap.hpp>
#include <teserra/scene/tileset.hpp>
#include <teserra/scene/transform.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <memory>
#include <string_view>

using namespace teserra;
using namespace teserra::scene;

TEST_CASE("Physics: the tileset of a tilemap says which tiles are ground", "[scene][physics][tiles]") {
    const std::unique_ptr<rhi::null::NullDevice> device = rhi::null::createHeadlessDevice({});
    assets::AssetRegistry registry;
    const auto tilesetOf = [&](std::string_view path, bool secondSolid) {
        return registry.load<Tileset>(path, [&] {
            constexpr std::array<std::byte, 8> kTwoTexels{};
            const assets::Asset<renderer::Texture> art = registry.load<renderer::Texture>(
                "test://tiles.png", [&] { return renderer::Texture::create(*device, {2, 1}, kTwoTexels); });
            return Tileset::grid(art, {.cellSize = {1, 1}}, {{.solid = true}, {.solid = secondSolid}});
        });
    };

    Scene scene("level");
    const ecs::Entity map = scene.spawn();
    scene.add<Transform>(map);
    TilemapLayer& layer = scene.add<Tilemap>(map, Tilemap{.tileSize = {1.0F, 1.0F}}).addLayer("ground");
    layer.setTile({0, 0}, 1);
    layer.setTile({4, 0}, 2);
    scene.add<TilemapCollider2D>(map);
    const auto isGround = [&](f32 x) {
        scene.world().resource<Time>().advance(1.0F / 60.0F, 1.0F / 60.0F);
        scene.run(ecs::Phase::FixedUpdate);
        return scene.world().resource<PhysicsWorld2D>().raycast({x, 3.0F}, {0.0F, -5.0F}).has_value();
    };
    CHECK_FALSE(isGround(0.5F)); // nothing says which tiles are solid

    scene.add<TilemapRenderer>(map, TilemapRenderer{.tileset = tilesetOf("test://first", false)});
    CHECK(isGround(0.5F));
    CHECK_FALSE(isGround(4.5F));

    // Another tileset, and then the component's own list, which goes first.
    scene.world().get<TilemapRenderer>(map).tileset = tilesetOf("test://second", true);
    CHECK(isGround(4.5F));
    scene.world().get<TilemapCollider2D>(map).tiles = {{}, {.solid = true}};
    CHECK_FALSE(isGround(0.5F));
    CHECK(isGround(4.5F));
}
