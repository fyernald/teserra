#pragma once

// Camera zoom (docs/architecture/ecs.md#game-feel): a zoom that stays inside limits, eases to its goal and
// can keep pixel art on whole pixels.
//
//   scene.add<CameraZoom>(camera, CameraZoom{.min = 0.5F, .max = 3.0F, .smoothTime = 0.2F});
//   scene.world().get<CameraZoom>(camera).zoom = 2.0F; // eases in to twice the size

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/component_meta.hpp>
#include <teserra/ecs/type_key.hpp>

#include <string_view>

namespace teserra::ecs {
class SystemContext;
}

namespace teserra::scene {

/// How much a camera shows, next to a `Camera` with an `Orthographic` projection: the view is the camera's
/// `Orthographic::height` divided by the zoom, so 2 shows half the height (everything twice as large) and
/// 0.5 shows twice the height. Render extraction applies it, where the size of the view is known, and
/// leaves the Camera component as the game set it.
///
/// The zoom moves toward `zoom` on game time (a critically damped spring, like CameraFollow); the game sets
/// `zoom` and the limits keep it between `min` and `max`.
struct CameraZoom {
    /// The zoom the camera moves toward: 1 shows the camera's own height.
    f32 zoom = 1.0F;
    /// The lowest and highest zoom, both above 0. The goal and the zoom shown stay between them.
    f32 min = 0.1F;
    /// The highest zoom.
    f32 max = 10.0F;
    /// Seconds the zoom takes to close most of the distance to its goal; 0 sets it at once.
    f32 smoothTime = 0.0F;
    /// Shows pixel art on whole pixels: the screen pixels of a texel are rounded to a whole number (at least
    /// 1), so the zoom moves in steps and stays crisp. It needs a `PixelSnap` in the scene, which says how
    /// many texels a world unit has.
    bool wholePixels = false;

    // The state of the zoom; set by cameraZoomSystem(), not by the game.
    /// The zoom shown now, which moves toward `zoom`.
    f32 current = 1.0F;
    /// The speed of the zoom's smoothing.
    f32 velocity = 0.0F;
    /// Whether `current` was set from `zoom` yet.
    bool started = false;
};

/// `zoom` held between `min` and `max`. A `max` below `min` gives `min`, and a zoom that is not above 0 (or
/// NaN) gives `min`.
[[nodiscard]] f32 clampZoom(f32 zoom, f32 min, f32 max) noexcept;

/// The orthographic height a view of `zoom` shows: `baseHeight / zoom`. With `wholePixels` and a
/// `pixelsPerUnit` above 0, the height is the one that gives a whole number of screen pixels per texel (at
/// least one): `viewportPixelsY` is the height of the view in pixels. Falls back to the plain division when
/// a value it needs is not above 0.
[[nodiscard]] f32 zoomedHeight(f32 baseHeight, f32 zoom, bool wholePixels, f32 viewportPixelsY,
                               f32 pixelsPerUnit) noexcept;

/// Moves `current` toward `goal` on a critically damped spring; the same as smoothDamp() for one number. The
/// spring runs on the logarithm of the zoom, so zooming in and out feel the same.
[[nodiscard]] f32 smoothZoom(f32 current, f32 goal, f32& velocity, f32 smoothTime, f32 dt) noexcept;

/// The name the camera zoom system is registered under, to order a game's systems around it.
inline constexpr std::string_view kCameraZoomSystemName = "teserra.camera_zoom";

/// Moves the zoom of every CameraZoom toward its goal. Registered by Scene in PostUpdate.
void cameraZoomSystem(ecs::SystemContext& context);

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::CameraZoom, "CameraZoom");
TESERRA_FIELDS(teserra::scene::CameraZoom, zoom, min, max, smoothTime, wholePixels);
