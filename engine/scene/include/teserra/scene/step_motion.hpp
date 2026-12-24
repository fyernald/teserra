#pragma once

// Smooth drawing of what moves in fixed steps (docs/architecture/physics.md#between-the-steps).

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/component_meta.hpp>
#include <teserra/scene/transform.hpp>

namespace teserra::scene {

/// How the last fixed step moved an entity in the plane. A frame is drawn between two steps, so
/// transformSystem() gives such an entity a GlobalTransform between the two poses; its Transform stays where
/// the step put it. The physics system writes it for bodies (RigidBody2D::interpolate), and a game's own
/// fixed step system can write it for what it moves. Not saved: the next step makes it again.
struct StepMotion2D {
    /// Where the entity was before the step, relative to its parent.
    Vec2 fromPosition{0.0F};
    /// How it was turned before the step.
    Quat fromRotation{1.0F, 0.0F, 0.0F, 0.0F};
    /// Where the step put it. An entity that is elsewhere by now was moved by something else, and is drawn
    /// where it is: a teleport does not smear.
    Vec2 toPosition{0.0F};
    /// How the step turned it.
    Quat toRotation{1.0F, 0.0F, 0.0F, 0.0F};
};

/// `transform` as it is drawn `fraction` (Time::fixedStepFraction()) of the way through `motion`: turned the
/// shorter way, with its z and scale. `transform` itself when it is not where the step put it.
[[nodiscard]] Transform drawnTransform(const Transform& transform, const StepMotion2D& motion,
                                       f32 fraction) noexcept;

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::StepMotion2D, "StepMotion2D");
