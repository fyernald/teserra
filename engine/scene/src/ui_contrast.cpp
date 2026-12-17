#include <teserra/scene/ui_contrast.hpp>

#include <teserra/ecs/world.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/ui.hpp>

#include <algorithm>
#include <array>

namespace teserra::scene {

namespace {

// Deeper than any hierarchy the transform system accepts, so a cycle that was not asserted away ends.
constexpr int kMaxAncestors = 64;
// How many sprites one text is measured against: more layers than that are not stacked.
constexpr usize kMaxLayers = 8;

// The color behind the text of `entity`: the sprites on it and above it that can serve as a background
// (visible, and opaque enough), the nearest on top, blended over `base`. The walk ends at the first sprite
// that is opaque, as nothing under it shows.
Color backgroundOf(ecs::World& world, ecs::Entity entity, f32 minAlpha, Color base) {
    std::array<Color, kMaxLayers> layers{};
    usize count = 0;
    for (int step = 0; step < kMaxAncestors && !entity.isNull() && count < kMaxLayers; ++step) {
        const SpriteRenderer* sprite = world.tryGet<SpriteRenderer>(entity);
        if (sprite != nullptr && sprite->visible && sprite->tint.a >= minAlpha) {
            layers[count++] = sprite->tint;
            if (sprite->tint.a >= 1.0F) {
                break;
            }
        }
        const Parent* parent = world.tryGet<Parent>(entity);
        entity = parent != nullptr ? parent->entity : ecs::Entity{};
    }
    Color result = base;
    for (usize index = count; index > 0; --index) {
        result = compositeOver(layers[index - 1], result);
    }
    return result;
}

} // namespace

f32 relativeLuminance(Color color) noexcept {
    return (0.2126F * std::clamp(color.r, 0.0F, 1.0F)) + (0.7152F * std::clamp(color.g, 0.0F, 1.0F)) +
           (0.0722F * std::clamp(color.b, 0.0F, 1.0F));
}

f32 contrastRatio(Color a, Color b) noexcept {
    const f32 first = relativeLuminance(a);
    const f32 second = relativeLuminance(b);
    return (std::max(first, second) + 0.05F) / (std::min(first, second) + 0.05F);
}

Color compositeOver(Color top, Color bottom) noexcept {
    const f32 alpha = std::clamp(top.a, 0.0F, 1.0F);
    return {.r = (top.r * alpha) + (bottom.r * (1.0F - alpha)),
            .g = (top.g * alpha) + (bottom.g * (1.0F - alpha)),
            .b = (top.b * alpha) + (bottom.b * (1.0F - alpha)),
            .a = 1.0F};
}

void collectContrastIssues(ecs::World& world, std::vector<ContrastIssue>& issues,
                           const ContrastOptions& options) {
    Color fallback{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = 1.0F};
    bool first = true;
    for (const auto& [entity, camera] : world.view<const Camera>()) {
        if (first) {
            fallback = camera.clearColor;
            first = false;
        }
    }
    collectContrastIssues(world, issues, fallback, options);
}

void collectContrastIssues(ecs::World& world, std::vector<ContrastIssue>& issues, Color fallbackBackground,
                           const ContrastOptions& options) {
    issues.clear();
    const Color base = compositeOver(fallbackBackground, Color{});
    for (const auto& [entity, text, rect] : world.view<const Text, const UiRect>()) {
        if (!text.visible || !rect.visible || text.text.empty() || text.color.a <= 0.0F) {
            continue;
        }
        const Color background = backgroundOf(world, entity, options.minBackgroundAlpha, base);
        const Color foreground = compositeOver(text.color, background);
        const f32 ratio = contrastRatio(foreground, background);
        const f32 required = text.size >= options.largeTextSize ? options.large : options.normal;
        if (ratio < required) {
            issues.push_back({.entity = entity,
                              .ratio = ratio,
                              .required = required,
                              .text = foreground,
                              .background = background,
                              .size = text.size});
        }
    }
}

} // namespace teserra::scene
