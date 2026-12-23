#pragma once

// Camera blends (docs/architecture/ecs.md#game-feel): switch the view from one camera to another with a
// blend, for a cutscene, a boss room or a split between two points of interest.
//
//   // The output camera is the only entity with a Camera. The shots are plain entities with a Transform, and
//   // a CameraFollow and a CameraZoom if they should move on their own.
//   scene.add<CameraBlend>(output, CameraBlend{.to = bossShot, .duration = 1.2F});
//   // ... a CameraBlendFinished event comes when the blend arrives; the output then keeps riding the shot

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

/// Moves the camera entity it is on (the output, the one with the Camera) from one shot to another: `from`
/// and `to` are entities whose Transform (x and y) and CameraZoom say where a shot is, and neither needs a
/// Camera, so only the output is drawn. Both are read every frame, so shots that follow something keep
/// moving while the blend runs.
///
/// The blend goes from the pose of `from` to the pose of `to` over `duration` seconds along `ease`; when
/// `from` is null (or gone) it starts from where the output is when the blend starts, so switching to another
/// shot while a blend runs (assign a new CameraBlend to the output), or blending away from a hand-placed
/// camera, does not jump. When it arrives it stays: the output copies the pose of `to` every frame until the
/// CameraBlend is removed or replaced, which is what makes it a switch. The output's own CameraFollow rests
/// for as long as it has a CameraBlend.
///
/// The zoom moves on a logarithmic scale like CameraTransition's and stays between the output's CameraZoom
/// `min` and `max`; it is blended when the output and `to` both have a CameraZoom, and left alone otherwise.
/// A shot without a CameraZoom is at the output's own zoom when the blend starts. The blend runs after the
/// CameraTransition system, so on an output with both, the blend wins. It runs on game time, or real time
/// with `unscaled`.
struct CameraBlend {
    /// The shot the blend starts from; null starts from where the output is.
    ecs::Entity from{};
    /// The shot the blend goes to and then follows. Without a living entity with a Transform, the blend ends
    /// at once and the output stays where it is.
    ecs::Entity to{};
    /// Seconds from start to arrival; 0 or less cuts to `to` at once.
    f32 duration = 1.0F;
    /// The curve from the first shot to the second.
    Ease ease = Ease::QuadInOut;
    /// Runs on real time (Time::unscaledDeltaSeconds()): over a paused or frozen game.
    bool unscaled = false;

    // The state of the blend; set by cameraBlendSystem(), not by the game.
    /// Where the blend starts, in x and y.
    Vec2 startPosition{0.0F};
    /// The zoom the blend starts at.
    f32 startZoom = 1.0F;
    /// Seconds since the blend started.
    f32 time = 0.0F;
    /// Whether the system has read the start pose.
    bool started = false;
    /// Whether the blend arrived.
    bool finished = false;
};

/// The blend reached `to`; sent once. The output keeps following `to` afterwards.
struct CameraBlendFinished {
    /// The output camera.
    ecs::Entity camera{};
    /// The shot it arrived at.
    ecs::Entity to{};
};

/// How far along `blend` is after its time, with its curve: 0 to 1 (more or less on the way with the back and
/// elastic curves), exactly 1 once it has arrived.
[[nodiscard]] f32 blendProgress(const CameraBlend& blend) noexcept;

/// The name the camera blend system is registered under, to order a game's systems around it.
inline constexpr std::string_view kCameraBlendSystemName = "teserra.camera_blend";

/// Advances every CameraBlend and moves its camera. Registered by Scene in PostUpdate, after the follow, the
/// zoom and the transitions (so the shots are where they are going to be) and before the transform pass.
void cameraBlendSystem(ecs::SystemContext& context);

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::CameraBlendFinished, "CameraBlendFinished");
TESERRA_COMPONENT(teserra::scene::CameraBlend, "CameraBlend");
// Only what a game sets is saved in a scene: the state of the blend is not.
TESERRA_FIELDS(teserra::scene::CameraBlend, from, to, duration, ease, unscaled);
