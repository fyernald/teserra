#pragma once

// What the scene file reader and writer, and the codecs of the components that need one, share: ids as text
// and numbers as the text of a scene file. Private to the scene module.

#include <teserra/assets/json.hpp>
#include <teserra/assets/json_writer.hpp>
#include <teserra/core/types.hpp>

#include <array>
#include <charconv>
#include <cmath>
#include <functional>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <string_view>

namespace teserra::scene::detail {

using assets::JsonValue;
using assets::JsonWriter;

// ---- ids -------------------------------------------------------------------------------------------------

inline std::string idToText(u64 id) {
    return std::format("{:x}", id);
}

// A hex number of 1 to 16 digits, not 0.
inline std::optional<u64> idFromText(std::string_view text) {
    if (text.empty() || text.size() > 16) {
        return std::nullopt;
    }
    u64 id = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), id, 16);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size() || id == 0) {
        return std::nullopt;
    }
    return id;
}

// SplitMix64 from a random seed: ids that do not repeat between runs, scenes or people.
inline std::function<u64()> randomIds() {
    std::random_device device;
    auto state = std::make_shared<u64>((u64{device()} << 32U) | device());
    return [state] {
        *state += 0x9e3779b97f4a7c15ULL;
        u64 z = *state;
        z = (z ^ (z >> 30U)) * 0xbf58476d1ce4e5b9ULL;
        z = (z ^ (z >> 27U)) * 0x94d049bb133111ebULL;
        return z ^ (z >> 31U);
    };
}

// ---- numbers ---------------------------------------------------------------------------------------------

// The shortest text that reads back as the same f32, as a number: 0.1F is written 0.1, not
// 0.10000000149011612.
inline void writeF32(JsonWriter& json, f32 value) {
    // A whole number reads as 3, not 3.0 (it reads back as the same f32); minus zero keeps its sign.
    if (std::abs(value) < 1.0e9F && value == std::floor(value) && !(value == 0.0F && std::signbit(value))) {
        json.integer(static_cast<i64>(value));
        return;
    }
    std::array<char, 40> digits{};
    const auto written = std::to_chars(digits.data(), digits.data() + digits.size(), value);
    f64 widened = static_cast<f64>(value);
    std::from_chars(digits.data(), written.ptr, widened);
    json.number(widened);
}

inline void writeNumbers(JsonWriter& json, std::span<const f32> values) {
    json.beginArray(JsonWriter::Layout::Inline);
    for (const f32 value : values) {
        writeF32(json, value);
    }
    json.endArray();
}

// Exactly `count` numbers of an array.
inline bool readNumbers(const JsonValue& value, usize count, f32* out) {
    if (!value.isArray() || value.size() != count) {
        return false;
    }
    usize index = 0;
    bool ok = true;
    value.forEach([&](const JsonValue& element) {
        const std::optional<f64> number = element.asNumber();
        ok = ok && number.has_value() && std::isfinite(*number);
        out[index++] = number ? static_cast<f32>(*number) : 0.0F;
    });
    return ok;
}

} // namespace teserra::scene::detail
