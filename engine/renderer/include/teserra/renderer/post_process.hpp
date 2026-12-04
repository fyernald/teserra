#pragma once

// Post-processing of the main scene target (docs/architecture/renderer.md#post-processing): effects the
// renderer runs between the scene's passes and the composite, in this order: bloom, color grade, vignette.
// All are off by default, and a frame without them records exactly what it would without post-processing.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>

namespace teserra::renderer {

/// Light bleeding out of what is brighter than `threshold`. With an HDR scene target
/// (SceneTargetConfig::hdr) that is what exceeds the screen's range; without one nothing exceeds 1, so the
/// threshold must be below it.
struct Bloom {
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

inline constexpr u32 kMaxBloomLevels = 8;

/// Exposure, contrast, saturation and a tint. The defaults change nothing.
struct ColorGrade {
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

/// The effects of a frame (FramePacket::post).
struct PostProcess {
    Bloom bloom{};
    ColorGrade colorGrade{};
    Vignette vignette{};

    /// Whether any effect runs.
    [[nodiscard]] bool any() const noexcept {
        return bloom.enabled || colorGrade.enabled || vignette.enabled;
    }
};

} // namespace teserra::renderer
