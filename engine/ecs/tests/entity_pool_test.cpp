// Switched-off entities and entity pools: views skip a disabled entity, acquire and release switch entities
// on and off without allocating, a full pool fails or recycles the oldest, and Commands defer the switch.

#include <teserra/ecs/entity_pool.hpp>

#include <teserra/ecs/commands.hpp>
#include <teserra/ecs/world.hpp>
#include <teserra/test/allocation_counter.hpp>
#include <teserra/test/assert.hpp>

#include <catch2/catch_test_macros.hpp>

#include <set>
#include <tuple>
#include <vector>

using namespace teserra;
using namespace teserra::ecs;

namespace {

struct Position {
    int x = 0;
};
struct Health {
    int points = 100;
};

template <typename ViewType>
std::set<Entity> entitiesOf(ViewType&& view) {
    std::set<Entity> result;
    for (const auto& element : view) {
        result.insert(std::get<0>(element));
    }
    return result;
}

// A pool of `size` entities with a Position and a Health.
EntityPool makePool(World& world, usize size, PoolExhausted whenEmpty = PoolExhausted::Fail) {
    return EntityPool(world, {.size = size, .whenEmpty = whenEmpty}, [](World& target, Entity entity) {
        target.add<Position>(entity);
        target.add<Health>(entity);
    });
}

} // namespace

TEST_CASE("Disabled: views skip a switched-off entity, which keeps its components", "[ecs][disabled]") {
    World world;
    const Entity on = world.create();
    world.add<Position>(on, 1);
    const Entity off = world.create();
    world.add<Position>(off, 2);
    CHECK_FALSE(world.isDisabled(off));

    world.disable(off);

    CHECK(world.isDisabled(off));
    CHECK(world.isAlive(off));
    CHECK(world.entityCount() == 2);
    CHECK(entitiesOf(world.view<Position>()) == std::set<Entity>{on});
    CHECK(entitiesOf(world.view<Position>(exclude<Health>)) == std::set<Entity>{on});
    CHECK(world.get<Position>(off).x == 2);

    world.enable(off);

    CHECK_FALSE(world.isDisabled(off));
    CHECK(entitiesOf(world.view<Position>()) == std::set<Entity>{on, off});
}

TEST_CASE("Disabled: disabling and enabling twice does nothing", "[ecs][disabled]") {
    World world;
    const Entity entity = world.create();
    world.add<Position>(entity);

    world.enable(entity);
    world.disable(entity);
    world.disable(entity);
    CHECK(world.isDisabled(entity));
    world.enable(entity);
    world.enable(entity);
    CHECK_FALSE(world.isDisabled(entity));
    CHECK_FALSE(world.isDisabled(Entity{}));
}

TEST_CASE("Disabled: a view that names Disabled sees the switched-off entities", "[ecs][disabled]") {
    World world;
    const Entity on = world.create();
    world.add<Position>(on);
    const Entity off = world.create();
    world.add<Position>(off);
    world.disable(off);

    CHECK(entitiesOf(world.view<Disabled>()) == std::set<Entity>{off});
    CHECK(entitiesOf(world.view<Position, Disabled>()) == std::set<Entity>{off});
    CHECK(entitiesOf(world.view<Position>(exclude<Disabled>)) == std::set<Entity>{on});
}

TEST_CASE("Disabled: a view made before nothing is disabled still skips nothing", "[ecs][disabled]") {
    World world;
    const Entity entity = world.create();
    world.add<Position>(entity);

    CHECK(entitiesOf(world.view<Position>()) == std::set<Entity>{entity});
    world.disable(entity);
    CHECK(entitiesOf(world.view<Position>()).empty());
    CHECK(world.view<Position>().empty());
}

TEST_CASE("Disabled: destroying a switched-off entity removes the tag", "[ecs][disabled]") {
    World world;
    const Entity entity = world.create();
    world.disable(entity);

    world.destroy(entity);

    CHECK(world.view<Disabled>().empty());
}

#if TESERRA_ENABLE_ASSERTS

TEST_CASE("Disabled: switching entities during a view's iteration asserts", "[ecs][disabled][validation]") {
    World world;
    const Entity entity = world.create();
    world.add<Position>(entity);

    REQUIRE_ASSERTS([&] {
        for (auto [e, position] : world.view<Position>()) {
            world.disable(e);
        }
    }());
    CHECK_FALSE(world.isDisabled(entity));
}

#endif

TEST_CASE("EntityPool: makes its entities switched off, with their components", "[ecs][entity_pool]") {
    World world;
    EntityPool pool = makePool(world, 3);

    CHECK(pool.size() == 3);
    CHECK(pool.available() == 3);
    CHECK(pool.inUse() == 0);
    CHECK(world.entityCount() == 3);
    CHECK(world.view<Position>().empty());
    CHECK(world.pool<Position>().size() == 3);
}

TEST_CASE("EntityPool: acquire switches an entity on and release switches it off", "[ecs][entity_pool]") {
    World world;
    EntityPool pool = makePool(world, 2);

    const Entity first = pool.acquire();
    const Entity second = pool.acquire();

    CHECK_FALSE(first.isNull());
    CHECK_FALSE(second.isNull());
    CHECK(first != second);
    CHECK(pool.owns(first));
    CHECK(pool.isInUse(first));
    CHECK(pool.inUse() == 2);
    CHECK(pool.available() == 0);
    CHECK(entitiesOf(world.view<Position>()) == std::set<Entity>{first, second});

    pool.release(first);

    CHECK_FALSE(pool.isInUse(first));
    CHECK(pool.owns(first));
    CHECK(pool.available() == 1);
    CHECK(entitiesOf(world.view<Position>()) == std::set<Entity>{second});
    CHECK(pool.acquire() == first);
}

TEST_CASE("EntityPool: a released entity keeps its components", "[ecs][entity_pool]") {
    World world;
    EntityPool pool = makePool(world, 1);

    const Entity entity = pool.acquire();
    world.get<Health>(entity).points = 7;
    pool.release(entity);

    CHECK(world.get<Health>(entity).points == 7);
}

TEST_CASE("EntityPool: owns nothing that is not its own", "[ecs][entity_pool]") {
    World world;
    const Entity other = world.create();
    EntityPool pool = makePool(world, 2);

    CHECK_FALSE(pool.owns(other));
    CHECK_FALSE(pool.isInUse(other));
    CHECK_FALSE(pool.owns(Entity{}));
    CHECK_FALSE(pool.isInUse(Entity{}));
}

TEST_CASE("EntityPool: Fail gives the null entity when every entity is in use", "[ecs][entity_pool]") {
    World world;
    EntityPool pool = makePool(world, 2);
    const Entity first = pool.acquire();
    const Entity second = pool.acquire();

    CHECK(pool.acquire().isNull());
    CHECK(pool.inUse() == 2);

    pool.release(second);
    CHECK(pool.acquire() == second);
    CHECK(pool.isInUse(first));
}

TEST_CASE("EntityPool: an empty pool gives the null entity", "[ecs][entity_pool]") {
    World world;
    EntityPool failing = makePool(world, 0);
    EntityPool recycling = makePool(world, 0, PoolExhausted::RecycleOldest);

    CHECK(failing.acquire().isNull());
    CHECK(recycling.acquire().isNull());
    CHECK(failing.size() == 0);
}

TEST_CASE("EntityPool: RecycleOldest hands out the entity in use the longest", "[ecs][entity_pool]") {
    World world;
    EntityPool pool = makePool(world, 3, PoolExhausted::RecycleOldest);
    const Entity first = pool.acquire();
    const Entity second = pool.acquire();
    const Entity third = pool.acquire();

    // Everything is in use: the oldest comes back, and is now the newest.
    CHECK(pool.acquire() == first);
    CHECK(pool.acquire() == second);
    CHECK(pool.acquire() == third);
    CHECK(pool.acquire() == first);
    CHECK(pool.inUse() == 3);
    CHECK(entitiesOf(world.view<Position>()) == std::set<Entity>{first, second, third});

    // A release takes an entity out of the order: free ones are handed out before anything is recycled.
    pool.release(third);
    CHECK(pool.acquire() == third);
    CHECK(pool.acquire() == second); // the oldest now: second, then first, then third
}

TEST_CASE("EntityPool: release can take any entity in use out of the order", "[ecs][entity_pool]") {
    World world;
    EntityPool pool = makePool(world, 3, PoolExhausted::RecycleOldest);
    const Entity first = pool.acquire();
    const Entity second = pool.acquire();
    const Entity third = pool.acquire();

    pool.release(first); // the oldest
    pool.release(third); // the newest
    CHECK(pool.inUse() == 1);
    CHECK(pool.acquire() == third);
    CHECK(pool.acquire() == first);
    CHECK(pool.acquire() == second); // recycled: it has been in use the longest
}

TEST_CASE("EntityPool: acquire and release allocate nothing", "[ecs][entity_pool]") {
    World world;
    EntityPool pool = makePool(world, 1000, PoolExhausted::RecycleOldest);
    std::vector<Entity> held;
    held.reserve(1000);
    for (int round = 0; round < 2; ++round) { // warm-up: the Disabled pool has grown to the size it needs
        for (int i = 0; i < 1000; ++i) {
            held.push_back(pool.acquire());
        }
        for (const Entity entity : held) {
            pool.release(entity);
        }
        held.clear();
    }

    const test::AllocationCounter allocations;
    for (int i = 0; i < 1000; ++i) {
        held.push_back(pool.acquire());
    }
    for (int i = 0; i < 100; ++i) {
        static_cast<void>(pool.acquire()); // recycled
    }
    for (const Entity entity : held) {
        pool.release(entity);
    }

    CHECK(allocations.count() == 0);
    CHECK(pool.inUse() == 0);
}

TEST_CASE("EntityPool: Commands switch the entity when they are applied", "[ecs][entity_pool][commands]") {
    World world;
    EntityPool pool = makePool(world, 2);
    Commands commands(world);

    const Entity entity = pool.acquire(commands);

    // The pool counts it at once; the world switches it on when the buffer is applied.
    CHECK(pool.isInUse(entity));
    CHECK(world.isDisabled(entity));
    commands.apply();
    CHECK_FALSE(world.isDisabled(entity));
    CHECK(entitiesOf(world.view<Position>()) == std::set<Entity>{entity});

    // Inside a view's iteration, where a direct release would assert.
    for (const auto& [e, position] : world.view<Position>()) {
        pool.release(commands, e);
    }
    CHECK_FALSE(pool.isInUse(entity));
    CHECK_FALSE(world.isDisabled(entity));
    commands.apply();
    CHECK(world.isDisabled(entity));
    CHECK(world.view<Position>().empty());
}

TEST_CASE("EntityPool: acquiring and releasing in one buffer ends as the last one says",
          "[ecs][entity_pool][commands]") {
    World world;
    EntityPool pool = makePool(world, 1);
    Commands commands(world);

    const Entity entity = pool.acquire(commands);
    pool.release(commands, entity);
    CHECK(pool.acquire(commands) == entity);
    commands.apply();

    CHECK_FALSE(world.isDisabled(entity));
    CHECK(pool.isInUse(entity));
}

TEST_CASE("EntityPool: a recycled entity needs no switch in Commands", "[ecs][entity_pool][commands]") {
    World world;
    EntityPool pool = makePool(world, 1, PoolExhausted::RecycleOldest);
    Commands commands(world);
    const Entity first = pool.acquire();

    CHECK(pool.acquire(commands) == first);
    CHECK(commands.empty());
    CHECK_FALSE(world.isDisabled(first));
}

#if TESERRA_ENABLE_ASSERTS

TEST_CASE("EntityPool: releasing an entity that is not in use asserts", "[ecs][entity_pool][validation]") {
    World world;
    EntityPool pool = makePool(world, 1);
    const Entity stranger = world.create();
    const Entity entity = pool.acquire();
    pool.release(entity);

    REQUIRE_ASSERTS(pool.release(entity));
    REQUIRE_ASSERTS(pool.release(stranger));
}

TEST_CASE("EntityPool: handing out an entity World::destroy() destroyed asserts",
          "[ecs][entity_pool][validation]") {
    World world;
    SECTION("a free one") {
        EntityPool pool = makePool(world, 1);
        const Entity entity = pool.acquire();
        pool.release(entity);
        world.destroy(entity);
        REQUIRE_ASSERTS(static_cast<void>(pool.acquire()));
    }
    SECTION("a free one, through Commands") {
        EntityPool pool = makePool(world, 1);
        const Entity entity = pool.acquire();
        pool.release(entity);
        world.destroy(entity);
        Commands commands(world);
        REQUIRE_ASSERTS(static_cast<void>(pool.acquire(commands)));
    }
    SECTION("the oldest one in use, recycled") {
        EntityPool pool = makePool(world, 1, PoolExhausted::RecycleOldest);
        world.destroy(pool.acquire());
        REQUIRE_ASSERTS(static_cast<void>(pool.acquire()));
    }
}

#endif
