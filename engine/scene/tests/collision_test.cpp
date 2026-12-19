// Collision: boxes move against solid tiles without tunneling (scripted movement at up to and beyond one tile
// per frame), overlap events fire when colliders start and stop overlapping, and boxes and points swept in a
// straight line find the first tile or collider they meet.

#include <teserra/scene/collision.hpp>

#include <teserra/core/math.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/tile_queries.hpp>
#include <teserra/scene/tilemap.hpp>
#include <teserra/scene/transform.hpp>
#include <teserra/test/allocation_counter.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <numbers>
#include <optional>
#include <utility>
#include <vector>

using namespace teserra;
using namespace teserra::scene;
using Catch::Approx;

namespace {

constexpr TileId kWall = 1;

bool solid(TileId tile) {
    return tile == kWall;
}

// A floor along y = -1 (tiles cover [-1, 0)) and a wall at x = 5 from y = 0 to 4.
struct Level {
    Level() {
        TilemapLayer& layer = map.addLayer("walls");
        for (i32 x = -20; x < 20; ++x) {
            layer.setTile({x, -1}, kWall);
        }
        for (i32 y = 0; y < 5; ++y) {
            layer.setTile({5, y}, kWall);
        }
    }
    [[nodiscard]] const TilemapLayer& walls() const { return map.layers[0]; }

    Tilemap map{.tileSize = {1.0F, 1.0F}};
};

// Stands for "no way out" where a test goes on to check the way: no check expects it.
constexpr f32 kNoWay = 99.0F;

Aabb unitBoxAt(f32 x, f32 y) {
    return colliderBounds(Collider{.size = {0.8F, 0.8F}}, {x, y, 0.0F});
}

} // namespace

TEST_CASE("Collision: a box stops flush against a wall, at any speed", "[scene][collision]") {
    Level level;
    const TilemapQuery query(level.map, Mat4{1.0F});
    for (const f32 speed : {0.3F, 1.0F, 3.0F, 50.0F}) {
        // From x = 0 towards the wall at [5, 6), scripted frame by frame.
        Aabb box = unitBoxAt(0.0F, 1.5F);
        for (int frame = 0; frame < 40; ++frame) {
            const MoveResult result = moveAgainstTiles(query, level.walls(), solid, box, {speed, 0.0F});
            box.min.x += result.moved.x;
            box.max.x += result.moved.x;
        }
        CHECK(box.max.x == Approx(5.0F)); // never inside or past the wall
    }
}

TEST_CASE("Collision: falling boxes land on the floor and rest without sinking", "[scene][collision]") {
    Level level;
    const TilemapQuery query(level.map, Mat4{1.0F});
    Aabb box = unitBoxAt(0.0F, 10.0F);
    bool landed = false;
    for (int frame = 0; frame < 30; ++frame) {
        const MoveResult result =
            moveAgainstTiles(query, level.walls(), solid, box, {0.0F, -1.0F}); // one tile
        box.min.y += result.moved.y;
        box.max.y += result.moved.y;
        landed = landed || result.hitY;
    }
    CHECK(landed);
    CHECK(box.min.y == Approx(0.0F));
    // Resting on the floor, it slides freely along it.
    const MoveResult slide = moveAgainstTiles(query, level.walls(), solid, box, {2.0F, 0.0F});
    CHECK(slide.moved.x == Approx(2.0F));
    CHECK_FALSE(slide.hitX);
}

TEST_CASE("Collision: moving left and down, diagonally, and out of a wall", "[scene][collision]") {
    Level level;
    const TilemapQuery query(level.map, Mat4{1.0F});
    // From the right of the wall, moving left: stops at its right side (x = 6).
    const MoveResult left =
        moveAgainstTiles(query, level.walls(), solid, unitBoxAt(8.0F, 2.5F), {-5.0F, 0.0F});
    CHECK(left.hitX);
    CHECK(left.moved.x == Approx(-(8.0F - 0.4F - 6.0F)));
    // Diagonal into the corner of floor and wall: both axes stop.
    const MoveResult corner =
        moveAgainstTiles(query, level.walls(), solid, unitBoxAt(3.0F, 3.0F), {3.0F, -5.0F});
    CHECK(corner.hitX);
    CHECK(corner.hitY);
    CHECK(corner.moved.x == Approx(5.0F - 3.4F));
    CHECK(corner.moved.y == Approx(-(3.0F - 0.4F)));
    // A box that starts inside the wall can leave it.
    const MoveResult out = moveAgainstTiles(query, level.walls(), solid, unitBoxAt(5.5F, 2.5F), {2.0F, 0.0F});
    CHECK(out.moved.x == Approx(2.0F));
}

TEST_CASE("Collision: overlap events fire on enter and on exit", "[scene][collision]") {
    Scene level("level");
    const auto spawnAt = [&](f32 x) {
        const ecs::Entity entity = level.spawn();
        level.add<Transform>(entity, Transform{.position = {x, 0.0F, 0.0F}});
        level.add<Collider>(entity, Collider{.size = {1.0F, 1.0F}});
        return entity;
    };
    const ecs::Entity player = spawnAt(0.0F);
    const ecs::Entity coin = spawnAt(3.0F);
    const ecs::Entity spike = spawnAt(-3.0F);

    ecs::EventCursor startedCursor;
    ecs::EventCursor endedCursor;
    std::vector<std::pair<ecs::Entity, ecs::Entity>> started;
    std::vector<std::pair<ecs::Entity, ecs::Entity>> ended;
    const auto frame = [&] {
        started.clear();
        ended.clear();
        level.run(ecs::Phase::PreUpdate);
        level.run(ecs::Phase::PostUpdate);
        level.world().resource<ecs::Events<CollisionStarted>>().read(
            startedCursor, [&](const CollisionStarted& event) { started.emplace_back(event.a, event.b); });
        level.world().resource<ecs::Events<CollisionEnded>>().read(
            endedCursor, [&](const CollisionEnded& event) { ended.emplace_back(event.a, event.b); });
    };
    frame();
    CHECK(started.empty());

    level.world().get<Transform>(player).position.x = 2.5F; // into the coin
    frame();
    REQUIRE(started.size() == 1);
    CHECK(((started[0] == std::pair(player, coin)) || (started[0] == std::pair(coin, player))));
    CHECK(ended.empty());
    frame(); // still overlapping: nothing new
    CHECK(started.empty());

    level.world().get<Transform>(player).position.x = 2.0F; // touching edges only: not overlapping
    frame();
    CHECK(ended.size() == 1);

    level.world().get<Transform>(player).position.x = -2.8F; // onto the spike, then the spike dies
    frame();
    CHECK(started.size() == 1);
    level.world().destroy(spike);
    frame();
    CHECK(ended.size() == 1);
}

TEST_CASE("Collision: a steady-state update allocates nothing", "[scene][collision][allocation]") {
    Scene level("level");
    for (int i = 0; i < 100; ++i) {
        const ecs::Entity entity = level.spawn();
        level.add<Transform>(entity, Transform{.position = {static_cast<f32>(i) * 0.7F, 0.0F, 0.0F}});
        level.add<Collider>(entity);
    }
    for (int warmUp = 0; warmUp < 3; ++warmUp) {
        level.run(ecs::Phase::PreUpdate);
        level.run(ecs::Phase::PostUpdate);
    }
    u64 allocations = 0;
    {
        const test::AllocationCounter counter;
        level.run(ecs::Phase::PreUpdate);
        level.run(ecs::Phase::PostUpdate);
        allocations = counter.count();
    }
    CHECK(allocations == 0);
    CHECK(level.world().resource<CollisionState>().overlapping.size() == 99);
}

TEST_CASE("Collision: events name the other entity of a pair", "[scene][collision]") {
    ecs::World world;
    const ecs::Entity hero = world.create();
    const ecs::Entity coin = world.create();
    const ecs::Entity bystander = world.create();
    const CollisionStarted started{.a = hero, .b = coin};
    CHECK(started.other(hero) == coin);
    CHECK(started.other(coin) == hero);
    CHECK_FALSE(started.other(bystander).has_value());
    const CollisionEnded ended{.a = hero, .b = coin};
    CHECK(ended.other(coin) == hero);
    CHECK_FALSE(ended.other(bystander).has_value());
}

TEST_CASE("Collision: layers and masks filter the pairs", "[scene][collision]") {
    constexpr u32 kPlayer = 1U << 0U;
    constexpr u32 kEnemy = 1U << 1U;
    constexpr u32 kBullet = 1U << 2U;
    CHECK(layersCollide(Collider{}, Collider{}));
    CHECK_FALSE(layersCollide(Collider{.layer = kEnemy, .mask = kPlayer},
                              Collider{.layer = kEnemy, .mask = kPlayer}));

    Scene level("level");
    const auto spawn = [&](Collider collider) {
        const ecs::Entity entity = level.spawn();
        level.add<Transform>(entity); // all at the origin: every box overlaps every other
        level.add<Collider>(entity, collider);
        return entity;
    };
    const ecs::Entity player = spawn({.layer = kPlayer, .mask = kEnemy});
    const ecs::Entity enemy = spawn({.layer = kEnemy, .mask = kPlayer | kBullet});
    spawn({.layer = kEnemy, .mask = kPlayer | kBullet});                  // enemies ignore each other
    const ecs::Entity bullet = spawn({.layer = kBullet, .mask = kEnemy}); // bullets ignore the player
    level.run(ecs::Phase::PostUpdate);                                    // adds the GlobalTransforms
    level.run(ecs::Phase::PostUpdate);

    const auto& overlapping = level.world().resource<CollisionState>().overlapping;
    CHECK(overlapping.size() == 4); // player with 2 enemies, bullet with 2 enemies
    const auto has = [&](ecs::Entity a, ecs::Entity b) {
        return std::ranges::any_of(overlapping, [&](const auto& pair) {
            return (pair.first == a && pair.second == b) || (pair.first == b && pair.second == a);
        });
    };
    CHECK(has(player, enemy));
    CHECK(has(bullet, enemy));
    CHECK_FALSE(has(player, bullet));
}

namespace {

// A deterministic scatter of colliders of mixed sizes (some spanning many cells, one huge) and layers.
struct RandomScene {
    explicit RandomScene(u32 count, f32 cellSize = 2.0F) {
        level.world().insertResource<CollisionSettings>(CollisionSettings{.cellSize = cellSize});
        u32 seed = 12345;
        const auto next = [&seed] {
            seed = (seed * 1103515245U) + 12345U;
            return static_cast<f32>((seed >> 8U) & 0xFFFFU) / 65535.0F;
        };
        for (u32 i = 0; i < count; ++i) {
            const ecs::Entity entity = level.spawn();
            level.add<Transform>(
                entity, Transform{.position = {(next() * 60.0F) - 30.0F, (next() * 40.0F) - 20.0F, 0.0F}});
            const f32 size = i == 0 ? 50.0F : (i % 17 == 0 ? 6.0F : 0.3F + (next() * 1.5F));
            level.add<Collider>(entity, Collider{.size = {size, size * (0.5F + next())},
                                                 .layer = 1U << (i % 3U),
                                                 .mask = (i % 5U == 0) ? 0b011U : ~0U});
        }
        level.run(ecs::Phase::PostUpdate); // adds the GlobalTransforms
        level.run(ecs::Phase::PostUpdate);
    }

    // Every pair by testing all of them.
    [[nodiscard]] std::vector<std::pair<u32, u32>> bruteForce() const {
        const auto& boxes = level.world().resource<CollisionState>().boxes;
        std::vector<std::pair<u32, u32>> pairs;
        for (usize i = 0; i < boxes.size(); ++i) {
            for (usize j = i + 1; j < boxes.size(); ++j) {
                const auto& a = boxes[i];
                const auto& b = boxes[j];
                const bool meet = (a.layer & b.mask) != 0 && (b.layer & a.mask) != 0;
                const bool overlap = a.bounds.min.x < b.bounds.max.x && b.bounds.min.x < a.bounds.max.x &&
                                     a.bounds.min.y < b.bounds.max.y && b.bounds.min.y < a.bounds.max.y;
                if (meet && overlap) {
                    pairs.emplace_back(std::min(a.entity.index(), b.entity.index()),
                                       std::max(a.entity.index(), b.entity.index()));
                }
            }
        }
        std::ranges::sort(pairs);
        return pairs;
    }

    [[nodiscard]] std::vector<std::pair<u32, u32>> found() const {
        std::vector<std::pair<u32, u32>> pairs;
        for (const auto& [a, b] : level.world().resource<CollisionState>().overlapping) {
            pairs.emplace_back(std::min(a.index(), b.index()), std::max(a.index(), b.index()));
        }
        std::ranges::sort(pairs);
        return pairs;
    }

    Scene level{"random"};
};

} // namespace

TEST_CASE("Collision grid: the same pairs as testing every pair, once each", "[scene][collision][grid]") {
    for (const f32 cellSize : {0.5F, 2.0F, 7.0F}) {
        const RandomScene scene(600, cellSize);
        const std::vector<std::pair<u32, u32>> found = scene.found();
        CHECK(std::ranges::adjacent_find(found) == found.end()); // no duplicates
        CHECK(found == scene.bruteForce());
        if (cellSize <= 2.0F) {
            CHECK_FALSE(scene.level.world().resource<CollisionState>().large.empty()); // the 50-unit box
        }
    }
}

TEST_CASE("Collision grid: colliders that meet little or nothing lose no pair", "[scene][collision][grid]") {
    for (const f32 cellSize : {2.0F, 25.0F}) {
        RandomScene scene(600, cellSize);
        // Most collide with nothing or with one layer only, so whole cells have no partner for them.
        for (auto [entity, collider] : scene.level.world().view<Collider>()) {
            const u32 i = entity.index();
            collider.mask = i % 3U == 0 ? 0U : (i % 3U == 1U ? 1U << ((i / 3U) % 3U) : ~0U);
        }
        scene.level.run(ecs::Phase::PostUpdate);
        const std::vector<std::pair<u32, u32>> found = scene.found();
        CHECK_FALSE(found.empty());
        CHECK(found == scene.bruteForce());
    }
}

TEST_CASE("Collision grid: box and radius queries", "[scene][collision][grid]") {
    const RandomScene scene(400);
    const CollisionState& state = scene.level.world().resource<CollisionState>();
    std::vector<ecs::Entity> found;
    const Aabb area{.min = {-5.0F, -3.0F, 0.0F}, .max = {4.0F, 6.0F, 0.0F}};
    queryBox(state, area, ~0U, found);
    usize expected = 0;
    for (const auto& box : state.boxes) {
        expected += box.bounds.min.x < area.max.x && area.min.x < box.bounds.max.x &&
                            box.bounds.min.y < area.max.y && area.min.y < box.bounds.max.y
                        ? 1
                        : 0;
    }
    CHECK(found.size() == expected);
    std::ranges::sort(found, {}, [](ecs::Entity e) { return e.index(); });
    CHECK(std::ranges::adjacent_find(found) == found.end());

    found.clear();
    queryRadius(state, {1.0F, 1.0F}, 3.0F, 0b010U, found);
    usize inCircle = 0;
    for (const auto& box : state.boxes) {
        const f32 dx = std::max({box.bounds.min.x - 1.0F, 0.0F, 1.0F - box.bounds.max.x});
        const f32 dy = std::max({box.bounds.min.y - 1.0F, 0.0F, 1.0F - box.bounds.max.y});
        inCircle += (box.layer & 0b010U) != 0 && (dx * dx) + (dy * dy) < 9.0F ? 1 : 0;
    }
    CHECK(found.size() == inCircle);

    found.clear();
    queryBox(state, Aabb{.min = {-100.0F, -100.0F, 0.0F}, .max = {100.0F, 100.0F, 0.0F}}, ~0U,
             found); // many cells
    CHECK(found.size() == state.boxes.size());
}

TEST_CASE("Collision grid: steady-state updates and queries allocate nothing",
          "[scene][collision][grid][allocation]") {
    RandomScene scene(500);
    std::vector<ecs::Entity> found;
    found.reserve(512);
    scene.level.run(ecs::Phase::PostUpdate);
    const test::AllocationCounter counter;
    scene.level.run(ecs::Phase::PostUpdate);
    queryRadius(scene.level.world().resource<CollisionState>(), {0.0F, 0.0F}, 5.0F, ~0U, found);
    CHECK(counter.count() == 0);
}

TEST_CASE("Collision: a free box is not pushed, one in a tile leaves by the nearest side",
          "[scene][collision]") {
    Level level;
    const TilemapQuery query(level.map, Mat4{1.0F});
    const Vec2 still =
        pushOutOfTiles(query, level.walls(), solid, unitBoxAt(0.0F, 1.5F), 2.0F).value_or(Vec2{kNoWay});
    CHECK(still == Vec2{0.0F});
    // Resting against a tile is free too.
    const Vec2 resting =
        pushOutOfTiles(query, level.walls(), solid, unitBoxAt(4.6F, 1.5F), 2.0F).value_or(Vec2{kNoWay});
    CHECK(resting == Vec2{0.0F});
    // A little into the floor: up. A little into the wall from either side: back out that side.
    const Vec2 up =
        pushOutOfTiles(query, level.walls(), solid, unitBoxAt(0.0F, 0.2F), 2.0F).value_or(Vec2{kNoWay});
    CHECK(up.x == 0.0F);
    CHECK(up.y == Approx(0.2F).margin(0.001));
    const Vec2 left =
        pushOutOfTiles(query, level.walls(), solid, unitBoxAt(4.9F, 2.5F), 2.0F).value_or(Vec2{kNoWay});
    CHECK(left.x == Approx(-0.3F).margin(0.001));
    CHECK(left.y == 0.0F);
    const Vec2 right =
        pushOutOfTiles(query, level.walls(), solid, unitBoxAt(6.2F, 2.5F), 2.0F).value_or(Vec2{kNoWay});
    CHECK(right.x == Approx(0.2F).margin(0.001));
}

TEST_CASE("Collision: pushed out of a corner and past every tile, never into another", "[scene][collision]") {
    Level level;
    const TilemapQuery query(level.map, Mat4{1.0F});
    const auto freeAfter = [&](Aabb box) {
        const Vec2 by = pushOutOfTiles(query, level.walls(), solid, box, 3.0F).value_or(Vec2{kNoWay});
        const Aabb moved{box.min + Vec3{by, 0.0F}, box.max + Vec3{by, 0.0F}};
        CHECK(by.x != kNoWay); // there is a way out
        CHECK_FALSE(query.anyOverlapping(level.walls(), moved, solid));
        return by;
    };
    // In the corner of the floor and the wall: both axes.
    const Vec2 corner = freeAfter(unitBoxAt(4.8F, 0.2F));
    CHECK(corner.x < 0.0F);
    CHECK(corner.y > 0.0F);
    // A box wider than a tile, over the wall's top end.
    freeAfter(colliderBounds(Collider{.size = {2.5F, 1.2F}}, {5.5F, 4.5F, 0.0F}));
}

TEST_CASE("Collision: between walls the open way is taken, and a shut-in box gets nothing",
          "[scene][collision]") {
    Tilemap map{.tileSize = {1.0F, 1.0F}};
    TilemapLayer& layer = map.addLayer("walls");
    // Two walls a tile apart and a ceiling-less shaft between them; the box is wider than the gap.
    for (i32 y = 0; y < 3; ++y) {
        layer.setTile({0, y}, kWall);
        layer.setTile({2, y}, kWall);
    }
    const TilemapQuery query(map, Mat4{1.0F});
    const Aabb wide = colliderBounds(Collider{.size = {1.4F, 0.8F}}, {1.5F, 2.3F, 0.0F});
    const Vec2 out = pushOutOfTiles(query, map.layers[0], solid, wide, 3.0F).value_or(Vec2{kNoWay});
    CHECK(out.x == 0.0F);
    CHECK(out.y == Approx(3.0F - 1.9F).margin(0.001));
    // Too far to the way out.
    CHECK_FALSE(pushOutOfTiles(query, map.layers[0], solid, wide, 0.5F));
}

TEST_CASE("Collision: pushing a box out allocates nothing", "[scene][collision][allocation]") {
    Level level;
    const TilemapQuery query(level.map, Mat4{1.0F});
    const test::AllocationCounter counter;
    const std::optional<Vec2> by = pushOutOfTiles(query, level.walls(), solid, unitBoxAt(4.9F, 0.2F), 3.0F);
    const u64 allocations = counter.count();
    CHECK(by);
    CHECK(allocations == 0);
}

TEST_CASE("Collision: a box swept in a straight line stops at the first solid tile, with its normal",
          "[scene][collision][sweep]") {
    const Level level;
    const TilemapQuery query(level.map, Mat4{1.0F});
    // A point falling onto the floor, whose top is at y = 0.
    const Aabb point{.min = {0.5F, 2.0F, 0.0F}, .max = {0.5F, 2.0F, 0.0F}};
    const TileHit floor =
        sweepTiles(query, level.walls(), solid, point, {0.0F, -5.0F}).value_or(TileHit{.distance = kNoWay});
    CHECK(floor.distance == Approx(2.0F));
    CHECK(floor.normal == Vec2{0.0F, 1.0F});
    // A box moving right and down into the wall at x = 5 touches its side first, along the whole move.
    const TileHit wall = sweepTiles(query, level.walls(), solid, unitBoxAt(3.0F, 2.0F), {4.0F, -0.5F})
                             .value_or(TileHit{.distance = kNoWay});
    CHECK(wall.normal == Vec2{-1.0F, 0.0F});
    CHECK(wall.distance == Approx(1.6F * math::length(Vec2{4.0F, -0.5F}) / 4.0F));
    // A move that stops short hits nothing.
    CHECK_FALSE(sweepTiles(query, level.walls(), solid, point, {0.0F, -1.5F}));
}

TEST_CASE("Collision: a swept point meets a slope along the slope's normal", "[scene][collision][sweep]") {
    Tilemap map{.tileSize = {1.0F, 1.0F}};
    map.addLayer("ground").setTile({0, 0}, kWall);
    const TilemapQuery query(map, Mat4{1.0F});
    const auto slope = [](TileId tile) {
        return TileCollision{.solid = tile == kWall, .shape = TileShape::Slope};
    };
    // Straight down at x = 0.5 onto ground rising to the right: the slope is at y = 0.5 there.
    const Aabb point{.min = {0.5F, 3.0F, 0.0F}, .max = {0.5F, 3.0F, 0.0F}};
    const TileHit hit =
        sweepTiles(query, map.layers[0], slope, point, {0.0F, -5.0F}).value_or(TileHit{.distance = kNoWay});
    CHECK(hit.distance == Approx(2.5F));
    CHECK(hit.normal.x == Approx(-std::numbers::sqrt2_v<f32> / 2.0F));
    CHECK(hit.normal.y == Approx(std::numbers::sqrt2_v<f32> / 2.0F));
}

namespace {

// Colliders of 2 x 2 at (3, 0) on layer 1 and at (6, 0) on layer 2, after a collision update.
struct ColliderRow {
    ColliderRow() {
        near = spawnBox({3.0F, 0.0F}, 1U);
        far = spawnBox({6.0F, 0.0F}, 2U);
        level.run(ecs::Phase::PostUpdate); // the GlobalTransforms, at its end
        level.run(ecs::Phase::PostUpdate); // the collision update with them
    }
    ecs::Entity spawnBox(Vec2 at, u32 layer) {
        const ecs::Entity entity = level.spawn();
        level.add<Transform>(entity, Transform{.position = {at, 0.0F}});
        level.add<Collider>(entity, Collider{.size = {2.0F, 2.0F}, .layer = layer});
        return entity;
    }
    [[nodiscard]] const CollisionState& state() const { return level.world().resource<CollisionState>(); }

    Scene level{"colliders"};
    ecs::Entity near{};
    ecs::Entity far{};
};

} // namespace

TEST_CASE("Collision: a cast point enters the nearest collider through the face it meets",
          "[scene][collision][grid]") {
    const ColliderRow row;
    const ColliderHit right = castColliders(row.state(), {0.0F, 0.0F}, {10.0F, 0.0F}, ~0U)
                                  .value_or(ColliderHit{.distance = kNoWay});
    CHECK(right.entity == row.near);
    CHECK(right.distance == Approx(2.0F));
    CHECK(right.normal == Vec2{-1.0F, 0.0F});
    // From above, coming down at an angle: through the top.
    const ColliderHit down = castColliders(row.state(), {2.5F, 3.0F}, {1.0F, -4.0F}, ~0U)
                                 .value_or(ColliderHit{.distance = kNoWay});
    CHECK(down.entity == row.near);
    CHECK(down.normal == Vec2{0.0F, 1.0F});
    CHECK(down.distance == Approx(math::length(Vec2{1.0F, -4.0F}) / 2.0F));
    // The mask skips the near one.
    const ColliderHit masked =
        castColliders(row.state(), {0.0F, 0.0F}, {10.0F, 0.0F}, 2U).value_or(ColliderHit{.distance = kNoWay});
    CHECK(masked.entity == row.far);
    CHECK(masked.distance == Approx(5.0F));
}

TEST_CASE("Collision: a cast point leaves a collider it starts in, and does not enter by sliding or grazing",
          "[scene][collision][grid]") {
    const ColliderRow row;
    // Starting inside the near one: the far one is the first it enters.
    const ColliderHit out = castColliders(row.state(), {3.0F, 0.0F}, {10.0F, 0.0F}, ~0U)
                                .value_or(ColliderHit{.distance = kNoWay});
    CHECK(out.entity == row.far);
    CHECK(out.distance == Approx(2.0F));
    // Along the tops of both, at y = 1.
    CHECK_FALSE(castColliders(row.state(), {0.0F, 1.0F}, {10.0F, 0.0F}, ~0U));
    // Down and to the left past the top-left corner of the near one, (2, 1), touching only that corner.
    CHECK_FALSE(castColliders(row.state(), {3.0F, 2.0F}, {-2.0F, -2.0F}, ~0U));
    // Short of it, and not moving at all.
    CHECK_FALSE(castColliders(row.state(), {0.0F, 0.0F}, {1.5F, 0.0F}, ~0U));
    CHECK_FALSE(castColliders(row.state(), {0.0F, 0.0F}, {0.0F, 0.0F}, ~0U));
}

TEST_CASE("Collision: casting a point allocates nothing", "[scene][collision][grid][allocation]") {
    const ColliderRow row;
    const test::AllocationCounter counter;
    const ColliderHit hit = castColliders(row.state(), {0.0F, 0.0F}, {10.0F, 0.0F}, ~0U)
                                .value_or(ColliderHit{.distance = kNoWay});
    CHECK(counter.count() == 0);
    CHECK(hit.distance == Approx(2.0F));
}
