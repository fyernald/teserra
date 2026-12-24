#pragma once

// A character that walks, jumps and rides platforms among the bodies of a scene
// (docs/architecture/physics.md#characters, #980): the hero of a platformer, who should neither tip over nor
// slide around like a crate.
//
//   const Entity hero = scene.spawn();
//   scene.add<Transform>(hero, Transform{.position = {0.0F, 2.0F, 0.0F}});
//   scene.add<RigidBody2D>(hero, RigidBody2D{.type = physics::BodyType::Kinematic});
//   scene.add<Collider2D>(hero, Collider2D{.shape = ColliderShape::Capsule, .size = {0.6F, 1.6F}});
//   scene.add<CharacterController2D>(hero);
//
//   // Each frame:
//   character.velocity.x = input.axis * 6.0F;
//   if (jump && character.grounded) {
//       character.velocity.y = 9.0F;
//   }

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/component_meta.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/type_key.hpp>

namespace teserra::scene {

/// Moves its entity as a character: along the ground, slopes and steps, against walls, through the air. Needs
/// a RigidBody2D of the type Kinematic and a Collider2D that is a Capsule or a Circle; the layers of that one
/// say what it runs into. The physics system moves it in each fixed step. Up is +y. The members after
/// `dropThrough` are what the last step found.
struct CharacterController2D {
    /// Its own velocity, in meters per second, without that of the ground it is on. A game sets x for
    /// walking, and y to jump. The step adds the gravity in the air and takes away what a wall, a ceiling or
    /// the ground stops. Leaving moving ground adds that one's velocity, landing on it takes it away.
    Vec2 velocity{0.0F};
    /// Times the gravity of the scene, in the air.
    f32 gravityScale = 1.0F;
    /// The steepest slope it stands and walks on, in radians; the slopes of tiles have 0.79 at the most. It
    /// slides down steeper ones.
    f32 maxSlope = 0.9F;
    /// The highest step it walks up without a jump, and down without leaving the ground, in meters.
    f32 stepHeight = 0.25F;
    /// The most force it pushes dynamic bodies with, in newtons; 0 makes walls of them.
    f32 pushForce = 50.0F;
    /// Falls through one-way ground, as while a player holds down.
    bool dropThrough = false;

    /// Whether it stands on the ground.
    bool grounded = false;
    /// Whether it hit its head.
    bool ceiling = false;
    /// The normal of the ground, of length 1; {0, 1} in the air.
    Vec2 groundNormal{0.0F, 1.0F};
    /// The velocity of the ground: of the platform that takes it along.
    Vec2 groundVelocity{0.0F};
    /// The entity with the collider it stands on; null in the air.
    ecs::Entity ground{};
    /// The normal of the wall it ran into, of length 1; {0, 0} for none.
    Vec2 wallNormal{0.0F};
};

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::CharacterController2D, "CharacterController2D");
// Not what the next step finds again.
TESERRA_FIELDS(teserra::scene::CharacterController2D, velocity, gravityScale, maxSlope, stepHeight, pushForce,
               dropThrough, grounded);
