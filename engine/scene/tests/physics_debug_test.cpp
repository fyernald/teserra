// Physics debug drawing (#981): off by default, and the solver's lines in the scene's debug draw when on.

#include <teserra/scene/physics_debug.hpp>

#include <teserra/renderer/debug_draw.hpp>
#include <teserra/scene/physics.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/time.hpp>
#include <teserra/scene/transform.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>

using namespace teserra;
using namespace teserra::scene;

namespace {

constexpr f32 kStep = 1.0F / 60.0F;

// The lines that a frame with one fixed step leaves in the debug draw.
usize frame(Scene& level) {
    auto& draw = level.world().resource<renderer::DebugDrawList>();
    draw.clear();
    level.world().resource<Time>().advance(kStep, kStep);
    level.run(ecs::Phase::FixedUpdate);
    level.run(ecs::Phase::PostUpdate);
    return draw.lineCount();
}

} // namespace

TEST_CASE("PhysicsDebug: draws the bodies of a scene while it is on", "[scene][physics][debug]") {
    Scene level("level");
    auto& debug = level.world().resource<PhysicsDebug>();
    debug.enabled = true;
    CHECK(frame(level) == 0); // no bodies, and no world for them
    CHECK(level.world().resource<PhysicsWorld2D>().world() == nullptr);
    debug.enabled = false;

    const ecs::Entity crate = level.spawn();
    level.add<Transform>(crate, Transform{.position = {2.0F, 5.0F, 0.0F}});
    level.add<RigidBody2D>(crate);
    level.add<Collider2D>(crate);
    CHECK(frame(level) == 0); // off by default

    debug.enabled = true;
    debug.z = 0.75F;
    const usize box = renderer::kDebugDrawCompiled ? 4 : 0;
    CHECK(frame(level) == box);
    const auto& draw = level.world().resource<renderer::DebugDrawList>();
    CHECK(std::ranges::all_of(draw.vertices(), [](const renderer::DebugVertex& vertex) {
        return vertex.position.z == 0.75F && std::abs(vertex.position.x - 2.0F) < 0.6F;
    }));

    debug.massCenters = true;
    CHECK(frame(level) == (renderer::kDebugDrawCompiled ? box + 2 : 0));
    debug.shapes = false;
    CHECK(frame(level) == (renderer::kDebugDrawCompiled ? 2U : 0U));
    // The debug draw as a whole can be off too.
    level.world().resource<renderer::DebugDrawList>().setEnabled(false);
    CHECK(frame(level) == 0);
}
