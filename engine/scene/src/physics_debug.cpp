#include <teserra/scene/physics_debug.hpp>

#include <teserra/renderer/debug_draw.hpp>
#include <teserra/scene/physics.hpp>

namespace teserra::scene {

void physicsDebugSystem(ecs::SystemContext& context) {
    const PhysicsDebug& debug = context.resource<const PhysicsDebug>();
    if (!debug.enabled) {
        return;
    }
    physics::World2D* world = context.resource<PhysicsWorld2D>().world();
    auto& draw = context.resource<renderer::DebugDrawList>();
    if (world == nullptr || !draw.isEnabled()) {
        return;
    }
    for (const physics::DebugLine& line : world->debugLines({.shapes = debug.shapes,
                                                             .contacts = debug.contacts,
                                                             .joints = debug.joints,
                                                             .massCenters = debug.massCenters,
                                                             .pointSize = debug.pointSize})) {
        draw.line({line.from, debug.z}, {line.to, debug.z}, line.color);
    }
}

} // namespace teserra::scene
