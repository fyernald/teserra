// Per-frame state hashes (part of #605): the same values hash the same everywhere, each registered component
// and resource has its own hash, and the first one that differs between two runs is found.

#include <teserra/scene/state_hash.hpp>

#include <teserra/core/random.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/transform.hpp>

#include <catch2/catch_test_macros.hpp>

#include <limits>
#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::scene;

namespace {

struct Health {
    i32 points = 10;
    f32 regeneration = 0.5F;
};

// A scene with three moving things, built the same way every time.
void populate(Scene& scene) {
    for (i32 index = 0; index < 3; ++index) {
        const ecs::Entity entity = scene.spawn();
        scene.add<Transform>(entity, Transform{.position = {static_cast<f32>(index), 2.0F, 0.0F}});
        scene.add<Health>(entity, Health{.points = 10 + index});
    }
}

std::vector<u64> hashes(const StateHasher& hasher, Scene& scene) {
    std::vector<u64> result;
    hasher.hash(scene.world(), result);
    return result;
}

} // namespace

TEST_CASE("StateHash: FNV-1a over little-endian bytes, and floats by value", "[scene][state_hash]") {
    StateHash empty;
    CHECK(empty.value() == 0xCBF29CE484222325ULL);
    StateHash one;
    one.add(u32{1});
    CHECK(one.value() == 0xAD2ACA7747985764ULL); // the same on every platform

    StateHash zero;
    zero.add(0.0F);
    StateHash negativeZero;
    negativeZero.add(-0.0F);
    CHECK(zero.value() == negativeZero.value());

    StateHash nan;
    nan.add(std::numeric_limits<f32>::quiet_NaN());
    StateHash otherNan;
    otherNan.add(-std::numeric_limits<f32>::quiet_NaN());
    CHECK(nan.value() == otherNan.value());

    // The order of the values counts.
    StateHash ab;
    ab.add(Vec2{1.0F, 2.0F});
    StateHash ba;
    ba.add(Vec2{2.0F, 1.0F});
    CHECK(ab.value() != ba.value());
    StateHash text;
    text.add(std::string_view{"ab"});
    StateHash split;
    split.add(std::string_view{"a"});
    split.add(std::string_view{"b"});
    CHECK(text.value() != split.value()); // the length is part of a text
}

TEST_CASE("StateHasher: the built-in hashes cover Transform and Random, the same for the same state",
          "[scene][state_hash]") {
    const StateHasher hasher = StateHasher::builtIn();
    CHECK(hasher.names() == std::vector<std::string>{"Transform", "Random", "RigidBody2D"});

    Scene first{"first"};
    Scene second{"second"};
    populate(first);
    populate(second);
    const std::vector<u64> start = hashes(hasher, first);
    REQUIRE(start.size() == 3);
    CHECK(hashes(hasher, second) == start);
    CHECK_FALSE(firstDifference(start, hashes(hasher, second)).has_value());

    // A thing that moved a little: the Transform hash differs, the Random one does not.
    ecs::Entity moved;
    second.world().forEachEntity([&](ecs::Entity entity) { moved = entity; });
    second.world().get<Transform>(moved).position.x += 1e-6F;
    std::vector<u64> drifted = hashes(hasher, second);
    CHECK(firstDifference(start, drifted) == 0U);
    CHECK(drifted[1] == start[1]);

    // A number drawn from the scene's generator.
    second.world().get<Transform>(moved).position.x -= 1e-6F;
    static_cast<void>(second.world().resource<Random>().nextFloat());
    drifted = hashes(hasher, second);
    CHECK(drifted[0] == start[0]);
    CHECK(firstDifference(start, drifted) == 1U);
}

TEST_CASE("StateHasher: a game's components and resources, in the order they were added",
          "[scene][state_hash]") {
    StateHasher hasher = StateHasher::builtIn();
    hasher.add<Health>("Health", [](StateHash& hash, const Health& health) {
        hash.add(health.points);
        hash.add(health.regeneration);
    });
    hasher.addResource<Health>("Boss health",
                               [](StateHash& hash, const Health& health) { hash.add(health.points); });
    CHECK(hasher.size() == 5);
    CHECK(hasher.names() ==
          std::vector<std::string>{"Transform", "Random", "RigidBody2D", "Health", "Boss health"});

    Scene scene{"game"};
    populate(scene);
    const std::vector<u64> without = hashes(hasher, scene);
    CHECK(without[4] == StateHash{}.value()); // no such resource: nothing was added

    scene.world().insertResource<Health>(Health{.points = 99});
    const std::vector<u64> with = hashes(hasher, scene);
    CHECK(firstDifference(without, with) == 4U);

    ecs::Entity hurt;
    scene.world().forEachEntity([&](ecs::Entity entity) { hurt = entity; });
    scene.world().get<Health>(hurt).points -= 1;
    CHECK(firstDifference(with, hashes(hasher, scene)) == 3U);

    // Appended to what is there.
    std::vector<u64> appended{7U};
    hasher.hash(scene.world(), appended);
    CHECK(appended.size() == 6);
}

TEST_CASE("firstDifference: lists of different lengths are not compared", "[scene][state_hash]") {
    const std::vector<u64> recorded{1U, 2U};
    CHECK_FALSE(firstDifference(recorded, std::vector<u64>{}).has_value());
    CHECK_FALSE(firstDifference(recorded, std::vector<u64>{1U, 2U, 3U}).has_value());
    CHECK(firstDifference(recorded, std::vector<u64>{1U, 3U}) == 1U);
}
