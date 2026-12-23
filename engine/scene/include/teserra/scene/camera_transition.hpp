#pragma once

// Camera transitions (docs/architecture/ecs.md#game-feel): ease a camera to a position and a zoom, for a
// cutscene or a change of room.
//
//   scene.add<CameraTransition>(camera, CameraTransition{.position = {30.0F, 4.0F}, .zoom = 2.0F, .duration
//   = 1.5F});
//   // ... a CameraTransitionFinished event comes when it ends

#include <teserra/core/easing.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/component_meta.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/type_key.hpp>
#include <teserra/scene/ease_names.hpp>

#include <string_view>

namespace teserra::ecs {
class SystemContext;
}

namespace teserra::scene {

/// Moves the camera entity it is on from where it is when the transition starts to `position` (its
/// Transform, x and y) and to `zoom` (its CameraZoom) over `duration` seconds along `ease`. While it runs,
/// the camera's CameraFollow rests; when it ends, the follow takes over again from where the camera is.
/// Adding a new one to a camera replaces the one that was there and starts from where the camera is now.
///
/// The zoom moves on a logarithmic scale, so a change from 1 to 4 looks as steady as one from 4 to 1, and it
/// stays between the CameraZoom's `min` and `max`. It runs on game time, or real time with `unscaled`.
struct CameraTransition {
    /// Where the camera ends, in x and y; unused with `movesPosition` off.
    Vec2 position{0.0F};
    /// Whether the transition moves the camera; false changes the zoom only.
    bool movesPosition = true;
    /// The zoom the camera ends at; 0 or less (and a camera without a CameraZoom) leaves the zoom alone.
    f32 zoom = 0.0F;
    /// Seconds from start to end; 0 or less gets there at once.
    f32 duration = 1.0F;
    /// The curve from the start to the end.
    Ease ease = Ease::QuadInOut;
    /// Runs on real time (Time::unscaledDeltaSeconds()): over a paused or frozen game.
    bool unscaled = false;

    // The state of the transition; set by cameraTransitionSystem(), not by the game.
    /// Where the camera was when the transition started.
    Vec2 fromPosition{0.0F};
    /// The zoom when the transition started.
    f32 fromZoom = 1.0F;
    /// Seconds since the transition started.
    f32 time = 0.0F;
    /// Whether the system has read the start pose.
    bool started = false;
    /// Whether the transition arrived.
    bool finished = false;
};

/// A transition reached its end.
struct CameraTransitionFinished {
    /// The camera that arrived.
    ecs::Entity camera{};
};

/// How far along `transition` is after its time, with its curve: 0 to 1 (more or less on the way with the
/// back and elastic curves), exactly 1 once it is done.
[[nodiscard]] f32 transitionProgress(const CameraTransition& transition) noexcept;

/// The zoom between `from` and `to` at `progress`, steady on a logarithmic scale; exact at both ends. Both
/// have to be above 0, else `to`.
[[nodiscard]] f32 blendZoom(f32 from, f32 to, f32 progress) noexcept;

/// The name the camera transition system is registered under, to order a game's systems around it.
inline constexpr std::string_view kCameraTransitionSystemName = "teserra.camera_transition";

/// Advances every CameraTransition and moves its camera. Registered by Scene in PostUpdate, before the camera
/// follow and the zoom.
void cameraTransitionSystem(ecs::SystemContext& context);

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::CameraTransition, "CameraTransition");
TESERRA_COMPONENT(teserra::scene::CameraTransitionFinished, "CameraTransitionFinished");
TESERRA_FIELDS(teserra::scene::CameraTransition, position, movesPosition, zoom, duration, ease, unscaled);
