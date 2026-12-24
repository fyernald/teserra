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
#include <teserra/rhi/handles.hpp>

#include <algorithm>

namespace teserra::scene {

/// How the picture is covered in a change of scene (#995), as renderer::ScreenFadeShape.
enum class FadeShape : u8 {
    /// Everywhere at once, the color growing denser.
    Fade,
    /// The color comes in from one side and leaves on the other.
    Wipe,
    /// A circle closes on a point, and opens from it.
    Iris,
    /// Block by block, in a random order that is the same every time.
    Dissolve,
    /// In the order a grayscale picture gives (#1002), stretched over the screen: black first, white last.
    Picture,
};

/// What covers the picture, a resource of every scene. The App writes it every frame (the fade of a
/// transition, or none); a game that fades by itself sets PostProcess::fade.
struct SceneFade {
    /// The color, linear; alpha is not used.
    Color color{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F};
    /// How much of the color covers the picture, 0 (nothing) to 1 (all of it).
    f32 amount = 0.0F;
    /// The way it is covered.
    FadeShape shape = FadeShape::Fade;
    /// Whether it is in its second half, when the picture is uncovered.
    bool uncover = false;
    /// Where the edge of a wipe moves, x to the right and y up.
    Vec2 direction{1.0F, 0.0F};
    /// The point an iris closes on, {0, 0} the top-left corner of the picture and {1, 1} its bottom-right
    /// one.
    Vec2 center{0.5F};
    /// How soft the edge is, 0 (sharp) to 1.
    f32 softness = 0.1F;
    /// The texture of FadeShape::Picture, which SceneTransition::picture keeps.
    rhi::TextureHandle picture{};
    /// Whether `picture` has an sRGB format.
    bool pictureSrgb = true;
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
