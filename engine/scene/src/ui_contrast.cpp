#include <teserra/scene/ui_contrast.hpp>

#include <teserra/ecs/world.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/render_components.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/text_markup.hpp>
#include <teserra/scene/ui.hpp>

#include "text_effects.hpp"

#include <algorithm>
#include <string_view>

namespace teserra::scene {

namespace {

// Deeper than any hierarchy the transform system accepts, so a cycle that was not asserted away ends.
constexpr int kMaxAncestors = 64;

// The color behind the text of `entity`: the sprites on it and above it that can serve as a background
// (visible, and opaque enough), the nearest on top, blended over `base`.
Color backgroundOf(ecs::World& world, ecs::Entity entity, f32 minAlpha, Color base) {
    Backdrop backdrop(minAlpha);
    for (int step = 0; step < kMaxAncestors && !entity.isNull(); ++step) {
        const SpriteRenderer* sprite = world.tryGet<SpriteRenderer>(entity);
        if (sprite != nullptr && !backdrop.add(sprite->visible, sprite->tint)) {
            break;
        }
        const Parent* parent = world.tryGet<Parent>(entity);
        entity = parent != nullptr ? parent->entity : ecs::Entity{};
    }
    return backdrop.over(base);
}

// Whether any of `text` can be seen: anything but spaces and line breaks.
bool hasInk(std::string_view text) noexcept {
    return text.find_first_not_of(" \n") != std::string_view::npos;
}

// Calls `use` with each color the text shows and the size it shows it at: the text's own, and with markup its
// own times each run's.
template <typename Use>
void forEachColor(const Text& text, MarkupResult& markup, const Use& use) {
    if (!text.markup) {
        use(text.color, text.size);
        return;
    }
    parseMarkup(text.text, markup);
    const std::string_view plain = markup.plain;
    u32 at = 0;
    bool own = false; // some of the text is in no run
    for (const MarkupRun& run : markup.runs) {
        own = own || hasInk(plain.substr(at, run.begin - at));
        at = run.end;
        if (run.image != 0) {
            continue; // an image has its own colors
        }
        if (!hasInk(plain.substr(run.begin, run.end - run.begin))) {
            continue;
        }
        const auto useTinted = [&](const Color& tint) {
            use(Color{.r = text.color.r * tint.r,
                      .g = text.color.g * tint.g,
                      .b = text.color.b * tint.b,
                      .a = text.color.a * tint.a},
                text.size * run.size);
        };
        if (!run.effects.rainbow) {
            useTinted(run.color);
            continue;
        }
        // Its letters go through all of them.
        constexpr u32 kHues = 12;
        for (u32 hue = 0; hue < kHues; ++hue) {
            useTinted(rainbowColor(static_cast<f32>(hue) / static_cast<f32>(kHues)));
        }
    }
    if (own || hasInk(plain.substr(at))) {
        use(text.color, text.size);
    }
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

Color Backdrop::over(Color base) const noexcept {
    Color result = base;
    for (usize index = m_count; index > 0; --index) {
        result = compositeOver(m_layers[index - 1], result);
    }
    return result;
}

Color highContrastTextColor(Color text, Color background, f32 minRatio) noexcept {
    if (contrastRatio(text, background) >= minRatio) {
        return text;
    }
    const Color black{.r = 0.0F, .g = 0.0F, .b = 0.0F, .a = text.a};
    const Color white{.r = 1.0F, .g = 1.0F, .b = 1.0F, .a = text.a};
    return contrastRatio(black, background) >= contrastRatio(white, background) ? black : white;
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
    MarkupResult markup;
    for (const auto& [entity, text, rect] : world.view<const Text, const UiRect>()) {
        if (!text.visible || !rect.visible || text.text.empty() || text.color.a <= 0.0F) {
            continue;
        }
        const Color background = backgroundOf(world, entity, options.minBackgroundAlpha, base);
        // One issue for a text: its part that is furthest below what a part of its size needs.
        ContrastIssue worst{.entity = entity, .background = background};
        f32 worstShare = 1.0F; // of what it needs
        forEachColor(text, markup, [&](Color color, f32 size) {
            const f32 required = size >= options.largeTextSize ? options.large : options.normal;
            const Color foreground = compositeOver(color, background);
            const f32 ratio = contrastRatio(foreground, background);
            if (color.a > 0.0F && ratio < required && ratio / required < worstShare) {
                worstShare = ratio / required;
                worst.ratio = ratio;
                worst.required = required;
                worst.text = foreground;
                worst.size = size;
            }
        });
        if (worstShare < 1.0F) {
            issues.push_back(worst);
        }
    }
}

} // namespace teserra::scene
