#include <teserra/renderer/render_target.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>

namespace teserra::renderer {

namespace {

Vec2 floorOf(Vec2 v) noexcept {
    return {std::floor(v.x), std::floor(v.y)};
}

} // namespace

UVec2 sceneTargetSize(const SceneTargetConfig& config, UVec2 outputSize) noexcept {
    return config.resolution.x != 0 && config.resolution.y != 0 ? config.resolution : outputSize;
}

std::optional<StretchMode> stretchModeFromName(std::string_view name) noexcept {
    constexpr std::array kModes{StretchMode::Integer, StretchMode::Fit, StretchMode::Fill,
                                StretchMode::Stretch};
    for (const StretchMode mode : kModes) {
        const std::string_view candidate = stretchModeName(mode);
        if (candidate.size() != name.size()) {
            continue;
        }
        bool same = true;
        for (usize i = 0; i < name.size() && same; ++i) {
            same = std::tolower(static_cast<unsigned char>(name[i])) == candidate[i];
        }
        if (same) {
            return mode;
        }
    }
    return std::nullopt;
}

namespace {

// Fit and Fill: one scale for both axes, taken from the axis that limits it, so that axis fills the output
// exactly and the other is rounded to whole pixels.
CompositeRect fittedRect(Vec2 scene, Vec2 output, bool cover) noexcept {
    const Vec2 ratio = output / scene;
    const bool widthLimits = cover ? ratio.x >= ratio.y : ratio.x <= ratio.y;
    const f32 scale = widthLimits ? ratio.x : ratio.y;
    const Vec2 size = widthLimits ? Vec2{output.x, std::round(scene.y * scale)}
                                  : Vec2{std::round(scene.x * scale), output.y};
    return {.position = floorOf((output - size) * 0.5F), .size = size, .scale = scale};
}

} // namespace

CompositeRect compositeRect(UVec2 sceneSize, UVec2 outputSize, StretchMode mode) noexcept {
    if (sceneSize.x == 0 || sceneSize.y == 0 || outputSize.x == 0 || outputSize.y == 0) {
        return {.position = Vec2{0.0F}, .size = Vec2{0.0F}, .scale = 0.0F};
    }
    if (mode != StretchMode::Integer) {
        const Vec2 sceneF{static_cast<f32>(sceneSize.x), static_cast<f32>(sceneSize.y)};
        const Vec2 outputF{static_cast<f32>(outputSize.x), static_cast<f32>(outputSize.y)};
        if (mode == StretchMode::Stretch) {
            const Vec2 ratio = outputF / sceneF;
            return {.position = Vec2{0.0F}, .size = outputF, .scale = ratio.x, .scaleY = ratio.y};
        }
        return fittedRect(sceneF, outputF, mode == StretchMode::Fill);
    }
    const u32 factor = std::min(outputSize.x / sceneSize.x, outputSize.y / sceneSize.y);
    const Vec2 scene{static_cast<f32>(sceneSize.x), static_cast<f32>(sceneSize.y)};
    const Vec2 output{static_cast<f32>(outputSize.x), static_cast<f32>(outputSize.y)};
    // Smaller than the scene: no integer factor fits, so it is scaled down to fit instead.
    const f32 scale =
        factor >= 1 ? static_cast<f32>(factor) : std::min(output.x / scene.x, output.y / scene.y);
    const Vec2 size = factor >= 1 ? scene * scale : floorOf(scene * scale);
    // Whole pixels, so every scene pixel covers the same number of output pixels.
    const Vec2 position = floorOf((output - size) * 0.5F);
    return {.position = position, .size = size, .scale = scale};
}

Vec2 outputToScene(const CompositeRect& rect, Vec2 outputPixel) noexcept {
    if (rect.scale <= 0.0F) {
        return Vec2{0.0F};
    }
    return (outputPixel - rect.position) / rect.axisScale();
}

} // namespace teserra::renderer
