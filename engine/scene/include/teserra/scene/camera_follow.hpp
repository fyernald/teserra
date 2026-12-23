#pragma once

// Camera follow (docs/architecture/ecs.md#game-feel): a camera that follows an entity with smoothing, a dead
// zone and look-ahead, and stays inside the limits of a level.
//
//   scene.add<CameraFollow>(camera, CameraFollow{.target = player, .smoothTime = 0.2F, .deadZone = {1.0F,
//   0.5F}}); scene.add<CameraLimits>(camera, CameraLimits{.min = {-20.0F, -10.0F}, .max = {20.0F, 10.0F}});

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/component_meta.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/type_key.hpp>

#include <string_view>

namespace teserra::ecs {
class SystemContext;
}

namespace teserra::scene {

/// Moves the Transform of the camera entity it is on toward `target`, in x and y (z stays as the game set
/// it). It runs on game time, so a pause or a hit-stop holds the camera still, and a camera whose target is
/// null or no longer alive stays where it is. On its first frame the camera jumps to the target.
///
/// A target with a Parent is followed by its GlobalTransform of the previous frame, one frame late; a target
/// without one by its Transform, so the camera shows the same frame as the target.
struct CameraFollow {
    /// The entity to follow; null follows nothing.
    ecs::Entity target{};
    /// Added to the target's position: where the target sits in the view (a little below the middle, say).
    Vec2 offset{0.0F};
    /// Seconds the camera takes to close most of the distance to its goal; 0 puts it there at once.
    f32 smoothTime = 0.15F;
    /// Half the size, in world units, of the box around the middle of the view in which the target moves
    /// without moving the camera.
    Vec2 deadZone{0.0F};
    /// How far, in world units, the camera moves ahead of a moving target, in the direction it moves; 0 is
    /// off.
    f32 lookAhead = 0.0F;
    /// Seconds the look-ahead takes to build up and to fade.
    f32 lookAheadSmoothTime = 0.3F;

    // The state of the follow; set by cameraFollowSystem(), not by the game.
    /// The speed of the camera's smoothing.
    Vec2 velocity{0.0F};
    /// How far the camera is ahead of the target now.
    Vec2 lookAheadOffset{0.0F};
    /// The speed of the look-ahead's smoothing.
    Vec2 lookAheadVelocity{0.0F};
    /// Where the target was in the update before.
    Vec2 lastTarget{0.0F};
    /// Whether the camera jumped to the target yet.
    bool started = false;
};

/// A world rectangle that the view of the Camera on the same entity stays inside, however the camera moves
/// and whatever its aspect ratio or zoom. A view larger than the rectangle on an axis is centered on it. Only
/// the view is moved (like CameraShake): the camera's Transform stays as it was, so the camera waits at an
/// edge until its goal is back inside. Applies to orthographic cameras.
struct CameraLimits {
    /// The corner of the rectangle with the smallest coordinates.
    Vec2 min{0.0F};
    /// The corner of the rectangle with the largest coordinates.
    Vec2 max{0.0F};
};

/// Moves `current` toward `target` like a critically damped spring and updates `velocity`: it closes most of
/// the distance in about `smoothTime` seconds and does not overshoot. For a fixed target the result after a
/// time is the same however it is cut into steps. A `smoothTime` of 0 or less returns `target`; a `dt` of 0
/// or less returns `current`.
[[nodiscard]] Vec2 smoothDamp(Vec2 current, Vec2 target, Vec2& velocity, f32 smoothTime, f32 dt) noexcept;

/// The camera position that keeps `target` inside the dead zone (a box of half size `halfSize` around the
/// camera): `camera` itself while the target is inside, else the nearest position that puts the target on the
/// box's edge.
[[nodiscard]] Vec2 applyDeadZone(Vec2 camera, Vec2 target, Vec2 halfSize) noexcept;

/// `center` moved so that a view of half size `halfView` lies inside [min, max]; on an axis where the view is
/// larger than the rectangle, the rectangle's middle.
[[nodiscard]] Vec2 limitView(Vec2 center, Vec2 halfView, Vec2 min, Vec2 max) noexcept;

/// The name the camera follow system is registered under, to order a game's systems around it.
inline constexpr std::string_view kCameraFollowSystemName = "teserra.camera_follow";

/// Moves every CameraFollow camera. Registered by Scene in PostUpdate, before the transform system.
void cameraFollowSystem(ecs::SystemContext& context);

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::CameraFollow, "CameraFollow");
TESERRA_COMPONENT(teserra::scene::CameraLimits, "CameraLimits");
// Only what a game sets is saved in a scene: the state of the follow is not.
TESERRA_FIELDS(teserra::scene::CameraFollow, target, offset, smoothTime, deadZone, lookAhead,
               lookAheadSmoothTime);
TESERRA_FIELDS(teserra::scene::CameraLimits, min, max);
