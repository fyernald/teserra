#pragma once

// Contrast of UI text (docs/guides/accessibility.md, #610, #771): the WCAG contrast ratio of a color pair,
// and an audit of a scene's UI that lists the texts a player with low vision may not read: each Text with a
// UiRect is compared with the plain color behind it. The audit is a check for developers (the debug UI's UI
// contrast window shows it), not something that changes the picture.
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
    /// The text's color, opaque after blending over the background.
    Color text{};
    /// The color behind the text, opaque after blending.
    Color background{};
    /// The size of the text, in UI units per em.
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
