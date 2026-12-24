#pragma once

// How a character moves (docs/architecture/physics.md#characters, #980): a body that walks and jumps by rules
// of its own instead of being pushed around by forces.

#include <teserra/core/math.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/physics/world2d.hpp>

namespace teserra::physics {

/// What a character's body wants to do in the next step. Up is +y.
struct CharacterMove {
    /// Its own velocity, in meters per second: on the ground x is the way along it, and y only counts when
    /// it is positive, for a jump; what the ground does comes on top.
    Vec2 velocity{0.0F};
    /// Whether it stood on the ground after the last step (CharacterResult::grounded).
    bool grounded = false;
    /// The normal of that ground (CharacterResult::groundNormal).
    Vec2 groundNormal{0.0F, 1.0F};
    /// The body it stood on (CharacterResult::ground), which takes it along; null for none. It
    /// may be gone since.
    BodyHandle ground{};
    /// Times the gravity of the world, while it is in the air.
    f32 gravityScale = 1.0F;
    /// The steepest ground it stands and walks on, in radians. Steeper is a wall that it slides down.
    f32 maxSlope = 0.9F;
    /// The highest step that it walks up without a jump, and down without leaving the ground, in meters.
    f32 stepHeight = 0.25F;
    /// The most force it pushes a dynamic body with that is in its way, in newtons.
    f32 pushForce = 50.0F;
    /// Falls through one-way ground.
    bool dropThrough = false;
};

/// What becomes of a CharacterMove.
struct CharacterResult {
    /// Its own velocity after what it ran into: without the part into a wall or a ceiling, 0 up and down on
    /// the ground. When it leaves the ground, the velocity of the ground is added.
    Vec2 velocity{0.0F};
    /// Whether it will stand on the ground.
    bool grounded = false;
    /// The normal of that ground, of length 1.
    Vec2 groundNormal{0.0F, 1.0F};
    /// The velocity of that ground where it stands.
    Vec2 groundVelocity{0.0F};
    /// The body it stands on; null for none.
    BodyHandle ground{};
    /// The number of the shape it stands on (ShapeDef::user).
    u64 groundUser = 0;
    /// The normal of the wall that it ran into, of length 1; 0 for none.
    Vec2 wallNormal{0.0F};
    /// Whether it hit its head.
    bool ceiling = false;
};

/// Moves a character in the next step of `seconds`: finds out how far `body` gets along the ground, slopes,
/// steps and walls, sets its velocity to that and pushes the dynamic bodies in its way. The body is
/// kinematic, and its first capsule or circle is the shape of the character, which collides with what the
/// layers of that shape say. Call it before each World2D::step(). Fails for another kind of body or shape. A
/// body that is not in the world is a bug in the caller (asserted).
[[nodiscard]] Result<CharacterResult> moveCharacter(World2D& world, BodyHandle body,
                                                    const CharacterMove& move, f32 seconds);

} // namespace teserra::physics
