#pragma once

// Colors as people write them: "#rrggbb" or "#rrggbbaa" in sRGB, read into and written from a linear Color
// (linearFromSrgb()), as a theme file holds them and a tool shows them.
//
//     const std::optional<Color> wood = colorFromHex("#e8c170");   // linear, opaque
//     const std::string shown = hexFromColor(*wood);              // "#e8c170"

#include <teserra/core/math.hpp>
#include <teserra/core/types.hpp>

#include <optional>
#include <string>
#include <string_view>

namespace teserra {

/// The 8-bit sRGB channel, 0 to 255, of a linear Color component: the inverse of linearFromSrgb(), with the
/// component clamped to [0, 1] first.
[[nodiscard]] u32 srgbFromLinear(f32 value) noexcept;

/// The linear color of "#rrggbb" (opaque) or "#rrggbbaa" in sRGB, in either case; the '#' may be left out.
/// Alpha is not sRGB. Anything else is std::nullopt.
[[nodiscard]] std::optional<Color> colorFromHex(std::string_view text) noexcept;

/// `color` as "#rrggbb" in sRGB, with "aa" after it when `withAlpha`, in lower case. Components outside
/// [0, 1] are clamped.
[[nodiscard]] std::string hexFromColor(const Color& color, bool withAlpha = false);

} // namespace teserra
