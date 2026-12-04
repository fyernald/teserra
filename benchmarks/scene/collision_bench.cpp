// Collision at scale (#390, #391): a survivors-like crowd of 5,000 enemies around a player, with 200 bullets,
// all moving every frame. Measures a frame's PostUpdate (transforms and the collision system) and 100 radius
// queries. Enemies are on a layer that ignores other enemies, as in the game; the broadphase still has to
// sort them out. Run the Release build: `teserra_scene_bench "[collision]"`.

#include <teserra/core/types.hpp>
#include <teserra/scene/collision.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/tile_queries.hpp>
#include <teserra/scene/tilemap.hpp>
#include <teserra/scene/transform.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

using namespace teserra;
using namespace teserra::scene;

namespace {

constexpr u32 kPlayer = 1U << 0U;
constexpr u32 kEnemy = 1U << 1U;
constexpr u32 kBullet = 1U << 2U;

struct Crowd {
    explicit Crowd(u32 enemies) {
        u32 seed = 7;
        const auto next = [&seed] {
            seed = (seed * 1103515245U) + 12345U;
            return static_cast<f32>((seed >> 8U) & 0xFFFFU) / 65535.0F;
        };
        const auto spawn = [&](Vec3 position, Collider collider) {
            const ecs::Entity entity = level.spawn();
            level.add<Transform>(entity, Transform{.position = position});
            level.add<Collider>(entity, collider);
            moving.push_back(entity);
        };
        spawn({0.0F, 0.0F, 0.0F}, {.size = {0.8F, 0.8F}, .layer = kPlayer, .mask = kEnemy});
        for (u32 i = 0; i < enemies; ++i) {
            // A ring 3 to 25 units around the player, denser near it, like enemies closing in.
            const f32 angle = next() * 6.2831853F;
            const f32 distance = 3.0F + (std::sqrt(next()) * 22.0F);
            spawn({std::cos(angle) * distance, std::sin(angle) * distance * 0.6F, 0.0F},
                  {.size = {0.7F, 0.7F}, .layer = kEnemy, .mask = kPlayer | kBullet});
        }
        for (u32 i = 0; i < 200; ++i) {
            spawn({(next() * 30.0F) - 15.0F, (next() * 18.0F) - 9.0F, 0.0F},
                  {.size = {0.2F, 0.2F}, .layer = kBullet, .mask = kEnemy});
        }
        level.run(ecs::Phase::PostUpdate);
        level.run(ecs::Phase::PostUpdate);
    }

    // Every entity circles the player a little, keeping its distance, so the grid changes every frame while
    // the crowd's density stays the same however many frames the benchmark runs (enemies that closed in would
    // all end up on the player).
    void move() {
        const f32 cosine = std::cos(0.01F);
        const f32 sine = std::sin(0.01F);
        for (usize i = 1; i < moving.size(); ++i) {
            Transform& transform = level.world().get<Transform>(moving[i]);
            const Vec3 p = transform.position;
            transform.position = Vec3{(p.x * cosine) - (p.y * sine), (p.x * sine) + (p.y * cosine), 0.0F};
        }
    }

    Scene level{"crowd"};
    std::vector<ecs::Entity> moving;
};

} // namespace

TEST_CASE("Collision: 5,000 enemies, 200 bullets", "[scene][collision][!benchmark]") {
    Crowd crowd(5000);
    std::vector<ecs::Entity> found;
    found.reserve(8192);
    const usize pairs = crowd.level.world().resource<CollisionState>().overlapping.size();
    REQUIRE(pairs > 0);

    BENCHMARK("move + PostUpdate (transforms, collisions)") {
        crowd.move();
        crowd.level.run(ecs::Phase::PostUpdate);
        return crowd.level.world().resource<CollisionState>().overlapping.size();
    };
    BENCHMARK("100 radius queries of 2 units") {
        const CollisionState& state = crowd.level.world().resource<CollisionState>();
        found.clear();
        for (int i = 0; i < 100; ++i) {
            queryRadius(state, {static_cast<f32>(i % 20) - 10.0F, static_cast<f32>(i / 20) - 2.0F}, 2.0F,
                        kEnemy, found);
        }
        return found.size();
    };
}

// The pile a horde makes around its target (#459): colliders that are only queried (mask 0), a few hundred
// deep in each cell.
TEST_CASE("Collision: 5,000 piled up that collide with nothing", "[scene][collision][!benchmark]") {
    Scene level{"pile"};
    u32 seed = 7;
    const auto next = [&seed] {
        seed = (seed * 1103515245U) + 12345U;
        return static_cast<f32>((seed >> 8U) & 0xFFFFU) / 65535.0F;
    };
    for (u32 i = 0; i < 5000; ++i) {
        const f32 angle = next() * 6.2831853F;
        const f32 distance = std::sqrt(next()) * 3.0F;
        const ecs::Entity entity = level.spawn();
        level.add<Transform>(
            entity, Transform{.position = {std::cos(angle) * distance, std::sin(angle) * distance, 0.0F}});
        level.add<Collider>(entity, Collider{.size = {0.7F, 0.7F}, .layer = kEnemy, .mask = 0});
    }
    level.run(ecs::Phase::PostUpdate);
    level.run(ecs::Phase::PostUpdate);
    REQUIRE(level.world().resource<CollisionState>().overlapping.empty());

    BENCHMARK("PostUpdate (transforms, collisions)") {
        level.run(ecs::Phase::PostUpdate);
        return level.world().resource<CollisionState>().overlapping.size();
    };
}

// Pushing bodies out of tiles that appeared over them (a wall raised into a crowd).
TEST_CASE("Collision: 200 boxes pushed out of a new wall", "[scene][collision][!benchmark]") {
    Tilemap map{.tileSize = {1.0F, 1.0F}};
    TilemapLayer& layer = map.addLayer("walls");
    for (i32 x = 0; x < 64; ++x) {
        layer.setTile({x, 4}, 1);
    }
    const TilemapQuery query(map, Mat4{1.0F});
    BENCHMARK("200 x pushOutOfTiles, reach 2") {
        f32 moved = 0.0F;
        for (int i = 0; i < 200; ++i) {
            const Vec3 center{static_cast<f32>(i % 60) + 1.3F, 4.1F + (0.004F * static_cast<f32>(i)), 0.0F};
            const std::optional<Vec2> by = pushOutOfTiles(
                query, map.layers[0], [](TileId tile) { return tile != kNoTile; },
                colliderBounds(Collider{.size = {0.6F, 0.4F}}, center), 2.0F);
            moved += by ? by->y : 0.0F;
        }
        return moved;
    };
}
