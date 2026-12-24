#pragma once

// Post-processing of the main scene target (docs/architecture/renderer.md#post-processing): effects the
// renderer runs between the scene's passes and the composite, in this order: bloom, color grade, the lens
// effects (distortion and chromatic aberration, one pass), vignette, color vision, fade. All are off by
// default, and a frame without them records exactly what it would without post-processing.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/rhi/handles.hpp>

#include <algorithm>
#include <array>

namespace teserra::renderer {

/// Light bleeding out of what is brighter than `threshold`. With an HDR scene target
/// (SceneTargetConfig::hdr) that is what exceeds the screen's range; without one nothing exceeds 1, so the
/// threshold must be below it.
struct Bloom {
    /// Whether the effect runs.
    bool enabled = false;
    /// The brightness (the largest channel, linear) above which a pixel blooms.
    f32 threshold = 1.0F;
    /// How far below the threshold the bloom starts, softly.
    f32 knee = 0.5F;
    /// How much of the blurred light is added back.
    f32 intensity = 0.5F;
    /// The steps of the blur, each half the size of the one before: more spread wider. 1 to kMaxBloomLevels.
    u32 levels = 5;
};

/// The most blur steps Bloom::levels can take.
inline constexpr u32 kMaxBloomLevels = 8;

/// Exposure, contrast, saturation and a tint. The defaults change nothing.
struct ColorGrade {
    /// Whether the effect runs.
    bool enabled = false;
    /// Stops: +1 doubles the light, -1 halves it.
    f32 exposure = 0.0F;
    /// Around middle gray (0.18 linear): 0 flattens to it.
    f32 contrast = 1.0F;
    /// 0 is gray, 1 as drawn.
    f32 saturation = 1.0F;
    /// Multiplies the color, in linear values; alpha is not used.
    Color tint{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = 1.0F};
};

/// The edges of the screen pulled toward `color`.
struct Vignette {
    /// Whether the effect runs.
    bool enabled = false;
    /// How much of `color` the far corners get, 0 to 1.
    f32 intensity = 0.5F;
    /// Where it starts, as a share of the way from the center to a corner.
    f32 radius = 0.4F;
    /// How much of that way it takes to reach full strength.
    f32 softness = 0.6F;
    /// Linear; alpha is not used.
    Color color{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F};
};

/// Red and blue pulled apart from the middle of the picture outward, as a lens does.
struct ChromaticAberration {
    /// Whether the effect runs.
    bool enabled = false;
    /// How far red and blue each move at the corners, in pixels of the scene target; nothing in the middle.
    f32 offset = 3.0F;

    /// Whether it changes the picture.
    [[nodiscard]] bool active() const noexcept { return enabled && offset > 0.0F; }
};

/// A ring that bends the picture around it, such as a blast's shockwave. A game grows `radius` and lowers
/// `strength` as it spreads.
struct Shockwave {
    /// In the scene target's UVs: {0, 0} its top-left corner, {1, 1} its bottom-right one.
    Vec2 center{0.5F};
    /// The ring's radius, as a share of the picture's height.
    f32 radius = 0.0F;
    /// How far the picture is pushed at the ring's middle, in pixels of the scene target; 0 is no ring.
    f32 strength = 0.0F;
};

/// A round patch where the air shimmers, as over a fire.
struct HeatHaze {
    /// As Shockwave::center.
    Vec2 center{0.5F};
    /// As a share of the picture's height.
    f32 radius = 0.0F;
    /// How far rows move at the middle of the patch, in pixels of the scene target; 0 is no haze.
    f32 strength = 0.0F;
};

/// How many shockwaves a Distortion has.
inline constexpr u32 kMaxShockwaves = 4;
/// How many heat hazes a Distortion has.
inline constexpr u32 kMaxHeatHazes = 3;

/// The picture bent: shockwaves and heat haze.
struct Distortion {
    /// Whether the effect runs.
    bool enabled = false;
    /// The rings that bend the picture.
    std::array<Shockwave, kMaxShockwaves> shockwaves{};
    /// The areas that shimmer.
    std::array<HeatHaze, kMaxHeatHazes> hazes{};
    /// Half the width of a shockwave's ring, as a share of the picture's height.
    f32 ringWidth = 0.06F;
    /// Seconds, for the haze to shimmer by; a game passes its own clock.
    f32 time = 0.0F;

    /// Whether any shockwave or haze changes the picture.
    [[nodiscard]] bool active() const noexcept {
        const auto bends = [](const auto& source) { return source.strength != 0.0F && source.radius > 0.0F; };
        return enabled && (std::ranges::any_of(shockwaves, bends) || std::ranges::any_of(hazes, bends));
    }
};

/// Which kind of color vision deficiency: the cones that are missing or weak.
enum class ColorVisionKind : u8 {
    /// No red cones: reds look dark, and red and green are confused.
    Protanopia,
    /// No green cones: red and green are confused (the most common).
    Deuteranopia,
    /// No blue cones: blue and green, yellow and violet are confused.
    Tritanopia,
};

/// A color vision deficiency (#744), as a matrix over the final picture in linear light: with `correct` off,
/// it shows what someone with the deficiency sees (a check for developers); with it on, it shifts the colors
/// they confuse toward ones they can tell apart (an option for players).
struct ColorVision {
    /// Whether the effect runs.
    bool enabled = false;
    /// The deficiency to simulate or correct.
    ColorVisionKind kind = ColorVisionKind::Deuteranopia;
    /// Off simulates the deficiency; on corrects for it.
    bool correct = false;
    /// 0 to 1: how severe the simulated deficiency is, or how much of the correction is applied. 0 changes
    /// nothing.
    f32 strength = 1.0F;

    /// Whether it changes the picture.
    [[nodiscard]] bool active() const noexcept { return enabled && strength > 0.0F; }
};

/// The 3x3 matrix of `vision` for linear RGB (`matrix * rgb`): the simulation matrices of Machado, Oliveira
/// and Fernandes (2009) at full severity, blended with the identity by `strength`; the correction adds the
/// error of that simulation back into the channels the viewer can use (red's into green and blue for
/// protanopia and deuteranopia, blue's into red and green for tritanopia). The identity when `vision` does
/// not change the picture.
[[nodiscard]] Mat3 colorVisionMatrix(const ColorVision& vision) noexcept;

/// How a ScreenFade covers the picture (#995).
enum class ScreenFadeShape : u8 {
    /// Everywhere at once, the color growing denser.
    Fade,
    /// From one side to the other.
    Wipe,
    /// From the edges in, around a circle that closes on a point.
    Iris,
    /// Block by block, in a random order that is the same every time.
    Dissolve,
    /// In the order a grayscale picture gives (#1002), stretched over the screen: black first, white last.
    Picture,
};

/// A flat color laid over the whole picture, as the last of all effects (#752): the screen fading to black
/// and back around a change of scene.
struct ScreenFade {
    /// Linear; alpha is not used.
    Color color{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F};
    /// How much of `color` covers the picture, 0 (none: no pass runs) to 1 (all of it).
    f32 amount = 0.0F;
    /// The way it covers the picture.
    ScreenFadeShape shape = ScreenFadeShape::Fade;
    /// Uncover the picture in the order it was covered in, while `amount` falls: a wipe that came in from the
    /// left then leaves to the right, and does not go back. An iris ignores it: it opens from its point.
    bool uncover = false;
    /// Where the edge of a wipe moves, x to the right and y up; any length but 0.
    Vec2 direction{1.0F, 0.0F};
    /// The point an iris closes on, in the scene target's UVs: {0, 0} its top-left corner.
    Vec2 center{0.5F};
    /// How soft the edge of any shape but a fade is: the share of the way it takes, 0 (sharp) to 1.
    f32 softness = 0.1F;
    /// The picture of ScreenFadeShape::Picture, of which the red channel counts; the texture must live as
    /// long as the frame does. Without one the shape is a fade.
    rhi::TextureHandle picture{};
    /// Whether `picture` has an sRGB format (Texture::format()), which sampling decodes.
    bool pictureSrgb = true;

    /// Whether it changes the picture.
    [[nodiscard]] bool active() const noexcept { return amount > 0.0F; }
};

/// The effects of a frame (FramePacket::post).
struct PostProcess {
    /// Glow around bright pixels.
    Bloom bloom{};
    /// Exposure, contrast, saturation and tint.
    ColorGrade colorGrade{};
    /// The edges of the screen pulled toward a color.
    Vignette vignette{};
    /// Red and blue pulled apart toward the corners.
    ChromaticAberration aberration{};
    /// Shockwaves and heat haze.
    Distortion distortion{};
    /// Last of all, over everything the other effects made, so it shows what the player gets.
    ColorVision colorVision{};
    /// Over all of them.
    ScreenFade fade{};
    /// The lens effects move the picture by whole multiples of this many pixels of the scene target, and
    /// sample it unfiltered: with the size of an art pixel on screen, pixel art stays crisp.
    u32 pixelStep = 1;

    /// Whether any effect runs.
    [[nodiscard]] bool any() const noexcept {
        return bloom.enabled || colorGrade.enabled || vignette.enabled || aberration.active() ||
               distortion.active() || colorVision.active() || fade.active();
    }
};

} // namespace teserra::renderer
