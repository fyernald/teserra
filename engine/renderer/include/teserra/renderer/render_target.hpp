#pragma once

// Render targets (docs/architecture/renderer.md#render-targets): the offscreen textures views render into.
// The renderer owns the main scene target, which passes draw into and the composite pass scales to the
// frame's output, and the targets games create for cameras (minimaps, portals, editor viewports).

#include <teserra/core/handle.hpp>
#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/rhi/format.hpp>

#include <optional>
#include <string_view>

namespace teserra::renderer {

/// A render target of a Renderer (Renderer::createRenderTarget()). The null handle is the main scene target.
using RenderTargetHandle = Handle<struct RenderTargetTag>;

/// Creation parameters of a render target for cameras.
struct RenderTargetDesc {
    /// Pixels; both above 0.
    UVec2 size{0U};
    /// A color format the RHI can render into and sample, such as Rgba8Srgb.
    rhi::Format colorFormat = rhi::Format::Rgba8Srgb;
    /// Format::Undefined for a target without depth.
    rhi::Format depthFormat = rhi::Format::Depth32Float;
    /// Shown by graphics debuggers; the textures add " color" and " depth".
    std::string_view debugName{};
};

/// How the composite brings an HDR scene target into the screen's range.
enum class ToneMapping : u8 {
    /// Narkowicz's fit of the ACES curve: bright light rolls off instead of clipping; it also changes the
    /// colors below 1.
    AcesFitted,
    /// Cuts at 1: colors in the screen's range show as drawn.
    Clamp
};

/// How the composite pass fits a scene target of a fixed resolution into the output (#615). It has no effect
/// while the scene target matches the output.
enum class StretchMode : u8 {
    /// The largest whole factor that fits, centered, with bars around it; an output smaller than the scene
    /// scales it down to fit. Every scene pixel covers the same number of output pixels: pixel art stays
    /// crisp.
    Integer,
    /// The largest scale that fits with the aspect ratio kept, centered, with bars on one axis. The scale is
    /// not a whole number, so with the nearest sampler some texels are a pixel wider than others.
    Fit,
    /// The smallest scale that covers the output with the aspect ratio kept, centered: the scene is cropped
    /// on one axis and there are no bars.
    Fill,
    /// The scene fills the output whatever its aspect ratio: texels are not square.
    Stretch,
};

/// The name of `mode` as the console and saved settings write it: "integer", "fit", "fill" or "stretch".
[[nodiscard]] constexpr std::string_view stretchModeName(StretchMode mode) noexcept {
    switch (mode) {
        case StretchMode::Integer:
            return "integer";
        case StretchMode::Fit:
            return "fit";
        case StretchMode::Fill:
            return "fill";
        case StretchMode::Stretch:
            return "stretch";
    }
    return "integer";
}

/// The mode `name` names, as stretchModeName() writes it (letters of any case), or nothing.
[[nodiscard]] std::optional<StretchMode> stretchModeFromName(std::string_view name) noexcept;

/// How the main scene target is sized and presented (RendererConfig::scene).
struct SceneTargetConfig {
    /// A fixed resolution in pixels, such as {320, 180} for pixel art: the composite pass scales it to the
    /// output by the largest integer factor that fits and fills the rest with `letterboxColor`. {0, 0}
    /// matches the output's size, so the scene is copied one to one.
    UVec2 resolution{0U};
    /// What the composite pass fills around the scaled scene, in linear values.
    Color letterboxColor{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F};
    /// How a fixed `resolution` is fitted into the output (Renderer::setSceneTarget() changes it while the
    /// game runs).
    StretchMode stretch = StretchMode::Integer;
    /// The scene is drawn in Rgba16Float instead of the output's format, so light above 1 survives to
    /// bloom and tone mapping.
    bool hdr = false;
    /// With hdr: how the composite shows what is above 1.
    ToneMapping toneMapping = ToneMapping::AcesFitted;
};

/// Where the composite pass puts the scene target in the output, in output pixels from the top-left corner.
struct CompositeRect {
    /// The top-left corner of the rectangle in the output.
    Vec2 position{0.0F};
    /// The width and height of the rectangle in output pixels.
    Vec2 size{0.0F};
    /// Output pixels per scene pixel: with StretchMode::Integer a whole number of at least 1, or below 1 when
    /// the output is smaller than the scene (it is then scaled down to fit, keeping its aspect ratio); with
    /// the other modes whatever the fit gives. With StretchMode::Stretch the horizontal one.
    f32 scale = 1.0F;
    /// Output pixels per scene pixel vertically when it differs from `scale` (StretchMode::Stretch); 0 means
    /// the same as `scale`.
    f32 scaleY = 0.0F;

    /// Output pixels per scene pixel on each axis.
    [[nodiscard]] Vec2 axisScale() const noexcept { return {scale, scaleY > 0.0F ? scaleY : scale}; }

    /// Whether every member is equal.
    friend bool operator==(const CompositeRect&, const CompositeRect&) = default;
};

/// The size of the main scene target for an output of `outputSize` pixels.
[[nodiscard]] UVec2 sceneTargetSize(const SceneTargetConfig& config, UVec2 outputSize) noexcept;

/// Where a scene of `sceneSize` pixels shows in an output of `outputSize` pixels, centered on whole pixels,
/// fitted as `mode` says. With StretchMode::Integer, scaled by the largest integer factor that fits, or, for
/// an output smaller than the scene, scaled down to fit instead. With StretchMode::Fill the rectangle reaches
/// beyond the output on the cropped axis (a negative position). Zero sizes give an empty rectangle.
[[nodiscard]] CompositeRect compositeRect(UVec2 sceneSize, UVec2 outputSize,
                                          StretchMode mode = StretchMode::Integer) noexcept;

/// The scene pixel under output pixel `outputPixel` (both from the top-left corner), for mouse input on a
/// letterboxed or stretched scene. Points in the letterbox map outside [0, scene size).
[[nodiscard]] Vec2 outputToScene(const CompositeRect& rect, Vec2 outputPixel) noexcept;

} // namespace teserra::renderer
