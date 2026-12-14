#pragma once

// The fade over a change of scene (docs/architecture/ecs.md#scene-fade, #752): a flat color laid over the
// whole picture. The App sets the SceneFade resource of the active scene while App::transitionTo() runs, and
// the render extraction puts it into the frame's post-processing as the last effect.
//
//   app.transitionTo(*menu, {.seconds = 0.6F});      // fades out, switches to `menu`, fades in
//
//   const SceneFade& fade = scene.world().resource<SceneFade>();    // what is covering the picture now

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>

#include <algorithm>

namespace teserra::scene {

/// What covers the picture, a resource of every scene. The App writes it every frame (the fade of a
/// transition, or none); a game that fades by itself sets PostProcess::fade.
struct SceneFade {
    /// The color, linear; alpha is not used.
    Color color{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F};
    /// How much of the color covers the picture, 0 (nothing) to 1 (all of it).
    f32 amount = 0.0F;
};

/// How much of the screen the fade covers `elapsed` seconds into a transition of `seconds`: 0 to 1 over the
/// first half and back to 0 over the second, so the middle is the moment to switch. 0 outside of the
/// transition.
[[nodiscard]] constexpr f32 fadeAmount(f32 elapsed, f32 seconds) noexcept {
    if (!(seconds > 0.0F) || elapsed <= 0.0F || elapsed >= seconds) {
        return 0.0F;
    }
    const f32 half = seconds * 0.5F;
    return std::clamp(elapsed < half ? elapsed / half : (seconds - elapsed) / half, 0.0F, 1.0F);
}

} // namespace teserra::scene
