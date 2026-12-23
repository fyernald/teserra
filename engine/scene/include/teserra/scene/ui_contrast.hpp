#pragma once

// Contrast of UI text (docs/guides/accessibility.md, #610, #771, #829): the WCAG contrast ratio of a color
// pair, and an audit of a scene's UI that lists the texts a player with low vision may not read: each Text
// with a UiRect is compared with the plain color behind it. The audit is a check for developers (the debug
// UI's UI contrast window shows it), not something that changes the picture; AccessibilitySettings::
// highContrast is the player's switch that does (highContrastTextColor()).
//
//   std::vector<ContrastIssue> issues;
//   collectContrastIssues(level.world(), issues);       // texts under 4.5 : 1 (3 : 1 for large ones)
//   const f32 ratio = contrastRatio(textColor, panelColor);
//
// Colors are the linear values the engine uses everywhere, which is what the luminance formula wants. The
// background is the tint of the nearest sprite behind the text (its own entity's, or an ancestor's), so a
// sprite with a picture on it is measured by its tint only; the audit says what it can tell from the
// components.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/ecs/entity.hpp>

#include <array>
#include <vector>

namespace teserra::ecs {
class World;
}

namespace teserra::scene {

/// The least contrast ratio WCAG 2 asks of normal text (level AA) ...
inline constexpr f32 kContrastAA = 4.5F;
/// ... of large text (level AA) ...
inline constexpr f32 kContrastAALarge = 3.0F;
/// ... and of normal text at level AAA.
inline constexpr f32 kContrastAAA = 7.0F;

/// The relative luminance of a linear color, 0 (black) to 1 (white); alpha is not used.
[[nodiscard]] f32 relativeLuminance(Color color) noexcept;

/// The WCAG contrast ratio of two colors, 1 (the same luminance) to 21 (black on white), the same either way
/// round; alpha is not used, so blend a translucent color over its background first (see compositeOver()).
[[nodiscard]] f32 contrastRatio(Color a, Color b) noexcept;

/// `top` drawn over `bottom` with the usual alpha blend; the result is opaque.
[[nodiscard]] Color compositeOver(Color top, Color bottom) noexcept;

/// The color behind a UI text: the tints of the sprites on its entity and its ancestors, nearest first, as
/// collectContrastIssues() and the high-contrast setting see them. A walk up the hierarchy adds each sprite
/// it meets and stops when add() says so; backdrop() blends the layers over a base color.
class Backdrop {
public:
    /// How many sprites one text is measured against: more layers than that are not stacked.
    static constexpr usize kMaxLayers = 8;

    /// `minAlpha`: a sprite fainter than this is not a background.
    explicit Backdrop(f32 minAlpha) noexcept
        : m_minAlpha(minAlpha) {}

    /// Adds the next sprite up the hierarchy, `tint` being its tint and `visible` whether it is drawn.
    /// Returns false when nothing farther up shows (an opaque sprite, or too many layers), so the walk can
    /// end.
    bool add(bool visible, Color tint) noexcept {
        if (visible && tint.a >= m_minAlpha) {
            m_layers[m_count++] = tint;
            if (tint.a >= 1.0F) {
                return false;
            }
        }
        return m_count < kMaxLayers;
    }

    /// The layers blended over `base`, the farthest first; opaque.
    [[nodiscard]] Color over(Color base) const noexcept;

private:
    std::array<Color, kMaxLayers> m_layers{};
    usize m_count = 0;
    f32 m_minAlpha;
};

/// The color a high-contrast UI draws a text in: `text` itself when its color has `minRatio` against
/// `background` (alpha is not used), and otherwise black or white, whichever stands out more. The alpha of
/// `text` is kept, so a fade still fades.
[[nodiscard]] Color highContrastTextColor(Color text, Color background, f32 minRatio = kContrastAAA) noexcept;

/// What collectContrastIssues() counts as a problem.
struct ContrastOptions {
    /// The least ratio for normal text.
    f32 normal = kContrastAA;
    /// The least ratio for large text.
    f32 large = kContrastAALarge;
    /// A text of this size (UI units per em) or more is large: 24 units is 18 pt on a 96 dpi screen.
    f32 largeTextSize = 24.0F;
    /// A sprite behind a text counts as its background from this alpha of its tint on; a fainter one is
    /// ignored.
    f32 minBackgroundAlpha = 0.5F;
};

/// A UI text whose contrast with its background is below what it needs.
struct ContrastIssue {
    /// The entity with the Text.
    ecs::Entity entity{};
    /// The contrast ratio found.
    f32 ratio = 1.0F;
    /// The least ratio it needs (ContrastOptions::normal or large).
    f32 required = kContrastAA;
    /// The text's color, opaque after blending over the background. Of a text with markup, the
    /// color of the part that is furthest below what it needs.
    Color text{};
    /// The color behind the text, opaque after blending.
    Color background{};
    /// The size of the text, or of that part of it, in UI units per em.
    f32 size = 0.0F;
};

/// Fills `issues` with every visible Text that has a UiRect and whose contrast is below `options`, in the
/// order of the view. A text with no sprite behind it (not on itself, not on an ancestor) is measured
/// against `fallbackBackground`, which is the first camera's clear color when it is not given. A text that is
/// empty or fully transparent is skipped.
void collectContrastIssues(ecs::World& world, std::vector<ContrastIssue>& issues,
                           const ContrastOptions& options = {});

/// The same with the background of texts that sit on no sprite given.
void collectContrastIssues(ecs::World& world, std::vector<ContrastIssue>& issues, Color fallbackBackground,
                           const ContrastOptions& options = {});

} // namespace teserra::scene
