#pragma once

// Physics debug drawing (docs/architecture/physics.md#seeing-it, #981): the solver's shapes, contacts, joints
// and centers of mass, drawn into the scene's renderer::DebugDrawList while the PhysicsDebug resource is
// enabled. The debug UI's Physics window has its switches.

#include <teserra/core/types.hpp>
#include <teserra/ecs/system_context.hpp>

#include <string_view>

namespace teserra::scene {

/// What of the bodies is drawn: a resource of every scene. Off by default.
struct PhysicsDebug {
    /// Whether anything is drawn.
    bool enabled = false;
    /// The outlines of the shapes, in a color for the state of the body.
    bool shapes = true;
    /// The points where shapes touch, with the normal there.
    bool contacts = true;
    /// The joints.
    bool joints = true;
    /// The centers of mass of dynamic bodies, with the axes of the body.
    bool massCenters = false;
    /// The size of a point, in meters.
    f32 pointSize = 0.1F;
    /// The height that all of it is drawn at.
    f32 z = 0.0F;
};

/// The name every scene's Schedule gives physicsDebugSystem(), in PostUpdate.
inline constexpr std::string_view kPhysicsDebugSystemName = "teserra.physics_debug";

/// Draws the bodies as the last fixed step left them, which is up to a step ahead of where their sprites are
/// (RigidBody2D::interpolate). Does nothing while PhysicsDebug::enabled is false. Reads the PhysicsDebug
/// resource; writes the PhysicsWorld2D and renderer::DebugDrawList resources.
void physicsDebugSystem(ecs::SystemContext& context);

} // namespace teserra::scene
