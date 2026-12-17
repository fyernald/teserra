#include "base64.hpp"

#include <teserra/core/types.hpp>

#include <array>
#include <string_view>

namespace teserra::assets::detail {

namespace {

// The value of a base64 digit (RFC 4648, the standard alphabet); -1 for any other character.
constexpr std::array<i8, 256> kBase64Digits = [] {
    std::array<i8, 256> digits{};
    digits.fill(-1);
    constexpr std::string_view kAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (usize i = 0; i < kAlphabet.size(); ++i) {
        digits[static_cast<u8>(kAlphabet[i])] = static_cast<i8>(i);
    }
    return digits;
}();

} // namespace

std::optional<std::vector<std::byte>> decodeBase64(std::string_view text) {
    if (text.size() % 4 != 0) {
        return std::nullopt;
    }
    const usize padding = text.ends_with("==") ? 2 : (text.ends_with('=') ? 1 : 0);
    std::vector<std::byte> bytes;
    bytes.reserve((text.size() / 4 * 3) - padding);
    for (usize at = 0; at < text.size(); at += 4) {
        const bool last = at + 4 == text.size();
        u32 group = 0;
        for (usize i = 0; i < 4; ++i) {
            const char character = text[at + i];
            const bool padded = last && i >= 4 - padding;
            const i8 digit = kBase64Digits[static_cast<u8>(character)];
            if (!padded && digit < 0) {
                return std::nullopt;
            }
            group = (group << 6U) | (padded ? 0U : static_cast<u32>(digit));
        }
        const usize groupBytes = last ? 3 - padding : 3;
        for (usize i = 0; i < groupBytes; ++i) {
            bytes.push_back(static_cast<std::byte>((group >> (16U - (8U * i))) & 0xFFU));
        }
    }
    return bytes;
}

} // namespace teserra::assets::detail
