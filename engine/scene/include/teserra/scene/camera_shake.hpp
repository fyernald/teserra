#pragma once

// Camera shake (docs/architecture/ecs.md#game-feel): trauma that decays, turned into an offset and a roll of
// the camera's view. The camera's Transform stays as the game set it.
//
//   level.add<CameraShake>(camera);
//   ctx.tryGet<CameraShake>(camera)->add(0.4F);   // a hit: shake, then settle

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/component_meta.hpp>
#include <teserra/ecs/type_key.hpp>

#include <algorithm>
#include <string_view>

namespace teserra::ecs {
class SystemContext;
}

namespace teserra::scene {

/// Shakes the view of the Camera on the same entity. The offset and roll grow with the square of the trauma,
/// so small hits barely move it and big ones hit hard.
struct CameraShake {
    /// 0 (still) to 1 (the full shake). add() raises it; it decays by itself.
    f32 trauma = 0.0F;
    /// Trauma lost per second of real time.
    f32 decayPerSecond = 1.5F;
    /// The offset at trauma 1, in world units, along each of the camera's x and y.
    f32 maxOffset = 0.6F;
    /// The roll at trauma 1, radians.
    f32 maxRoll = 0.05F;
    /// How fast the offset moves: new random targets per second.
    f32 frequency = 24.0F;
    /// Two cameras with the same seed shake alike.
    u32 seed = 1;
    /// Seconds of real time the shake has run, wrapped.
    f32 time = 0.0F;

    /// Adds trauma, up to 1.
    void add(f32 amount) noexcept { trauma = std::clamp(trauma + amount, 0.0F, 1.0F); }
};

/// How far the view moves, in the camera's space.
struct ShakeOffset {
    /// The movement of the view along x and y, in world units.
    Vec2 offset{0.0F};
    /// The turn of the view, in radians.
    f32 roll = 0.0F;
};

/// The offset of `shake` at its time and trauma: a pure function, and exactly zero without trauma.
[[nodiscard]] ShakeOffset shakeOffset(const CameraShake& shake) noexcept;

/// The name the camera shake system is registered under, to order a game's systems around it.
inline constexpr std::string_view kCameraShakeSystemName = "teserra.camera_shake";

/// Advances and decays every CameraShake on real time, so it keeps shaking through a hit-stop. Registered by
/// Scene in PostUpdate; render extraction applies the offsets.
void cameraShakeSystem(ecs::SystemContext& context);

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::CameraShake, "CameraShake");
TESERRA_FIELDS(teserra::scene::CameraShake, decayPerSecond, maxOffset, maxRoll, frequency, seed);
