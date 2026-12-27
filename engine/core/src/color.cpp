#include <teserra/core/color.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <system_error>

namespace teserra {

u32 srgbFromLinear(f32 value) noexcept {
    const f32 linear = std::clamp(value, 0.0F, 1.0F);
    const f32 encoded =
        linear <= 0.0031308F ? linear * 12.92F : (1.055F * std::pow(linear, 1.0F / 2.4F)) - 0.055F;
    return static_cast<u32>(std::lround(std::clamp(encoded, 0.0F, 1.0F) * 255.0F));
}

std::optional<Color> colorFromHex(std::string_view text) noexcept {
    const std::string_view digits = text.starts_with('#') ? text.substr(1) : text;
    if (digits.size() != 6 && digits.size() != 8) {
        return std::nullopt;
    }
    u32 value = 0;
    const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), value, 16);
    if (error != std::errc{} || end != digits.data() + digits.size()) {
        return std::nullopt;
    }
    const u32 rgba = digits.size() == 6 ? (value << 8U) | 0xFFU : value;
    return Color{.r = linearFromSrgb((rgba >> 24U) & 0xFFU),
                 .g = linearFromSrgb((rgba >> 16U) & 0xFFU),
                 .b = linearFromSrgb((rgba >> 8U) & 0xFFU),
                 .a = static_cast<f32>(rgba & 0xFFU) / 255.0F};
}

std::string hexFromColor(const Color& color, bool withAlpha) {
    const u32 rgb =
        (srgbFromLinear(color.r) << 16U) | (srgbFromLinear(color.g) << 8U) | srgbFromLinear(color.b);
    if (!withAlpha) {
        return std::format("#{:06x}", rgb);
    }
    const auto alpha = static_cast<u32>(std::lround(std::clamp(color.a, 0.0F, 1.0F) * 255.0F));
    return std::format("#{:06x}{:02x}", rgb, alpha);
}

} // namespace teserra
