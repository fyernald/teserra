#pragma once

// The moving words of a Text's markup (ADR-0045 slice 3, #954): where a glyph is and what color it has, from
// nothing but its place in the text and the time, so there is no state to keep and a replay shows the same.

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>
#include <teserra/scene/text_markup.hpp>

namespace teserra::scene {

/// The furthest textEffectOffset() moves a glyph in x or y, in ems.
inline constexpr f32 kTextEffectReach = 0.15F;

/// How far glyph `index` of a text is from its place `seconds` into the scene, in ems, y up.
[[nodiscard]] Vec2 textEffectOffset(TextEffects effects, u32 index, f64 seconds) noexcept;

/// The rainbow's color (linear, opaque) at `hue`, 0 to 1 and round again. The darkest one, purple, still has
/// a fifth of white's luminance.
[[nodiscard]] Color rainbowColor(f32 hue) noexcept;

/// The hue of glyph `index` of a rainbow `seconds` into the scene. A cycle takes over two seconds, well below
/// the three flashes a second of ADR-0037.
[[nodiscard]] f32 rainbowHue(u32 index, f64 seconds) noexcept;

} // namespace teserra::scene
