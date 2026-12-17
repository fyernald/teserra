#pragma once

// The members of a scene file codec (#662, #668): a member of a component written when it is not the default
// and read back, enums by name and assets by path. Private to the scene module: the codecs in
// scene_file_render.cpp and scene_file_audio.cpp share them.

#include <teserra/core/log.hpp>
#include <teserra/scene/scene_file.hpp>

#include "scene_file_detail.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <string_view>

namespace teserra::scene::detail::members {

// ---- one member of a component, written when it is not the default and read back
// ----------------------------

inline SceneMember result(bool ok) {
    return ok ? SceneMember::Read : SceneMember::Bad;
}

inline bool same(bool a, bool b) {
    return a == b;
}
inline bool same(i32 a, i32 b) {
    return a == b;
}
inline bool same(i16 a, i16 b) {
    return a == b;
}
inline bool same(u32 a, u32 b) {
    return a == b;
}
inline bool same(f32 a, f32 b) {
    return std::bit_cast<u32>(a) == std::bit_cast<u32>(b);
}
inline bool same(const Vec2& a, const Vec2& b) {
    return same(a.x, b.x) && same(a.y, b.y);
}
inline bool same(const Color& a, const Color& b) {
    return same(a.r, b.r) && same(a.g, b.g) && same(a.b, b.b) && same(a.a, b.a);
}
inline bool same(const Rect& a, const Rect& b) {
    return same(a.position, b.position) && same(a.size, b.size);
}

inline void emit(JsonWriter& json, bool value) {
    json.boolean(value);
}
inline void emit(JsonWriter& json, i32 value) {
    json.integer(value);
}
inline void emit(JsonWriter& json, i16 value) {
    json.integer(value);
}
inline void emit(JsonWriter& json, u32 value) {
    json.integer(static_cast<i64>(value));
}
inline void emit(JsonWriter& json, f32 value) {
    writeF32(json, value);
}
inline void emit(JsonWriter& json, const Vec2& value) {
    writeNumbers(json, std::array{value.x, value.y});
}
inline void emit(JsonWriter& json, const Color& value) {
    writeNumbers(json, std::array{value.r, value.g, value.b, value.a});
}
inline void emit(JsonWriter& json, const Rect& value) {
    writeNumbers(json, std::array{value.position.x, value.position.y, value.size.x, value.size.y});
}

// Writes `name` and `value` unless it is what `defaults` has.
template <typename T>
inline void put(JsonWriter& json, std::string_view name, const T& value, const T& defaults) {
    if (!same(value, defaults)) {
        json.key(name);
        emit(json, value);
    }
}

inline bool get(const JsonValue& value, bool& out) {
    const std::optional<bool> flag = value.asBool();
    out = flag.value_or(out);
    return flag.has_value();
}
inline bool get(const JsonValue& value, i32& out) {
    const std::optional<i64> number = value.asInt();
    const bool ok =
        number && *number >= std::numeric_limits<i32>::min() && *number <= std::numeric_limits<i32>::max();
    out = ok ? static_cast<i32>(*number) : out;
    return ok;
}
inline bool get(const JsonValue& value, i16& out) {
    const std::optional<i64> number = value.asInt();
    const bool ok =
        number && *number >= std::numeric_limits<i16>::min() && *number <= std::numeric_limits<i16>::max();
    out = ok ? static_cast<i16>(*number) : out;
    return ok;
}
inline bool get(const JsonValue& value, u32& out) {
    const std::optional<i64> number = value.asInt();
    const bool ok = number && *number >= 0 && *number <= std::numeric_limits<u32>::max();
    out = ok ? static_cast<u32>(*number) : out;
    return ok;
}
inline bool get(const JsonValue& value, f32& out) {
    const std::optional<f64> number = value.asNumber();
    const bool ok = number && std::isfinite(*number);
    out = ok ? static_cast<f32>(*number) : out;
    return ok;
}
inline bool get(const JsonValue& value, Vec2& out) {
    std::array<f32, 2> numbers{};
    const bool ok = readNumbers(value, 2, numbers.data());
    out = ok ? Vec2{numbers[0], numbers[1]} : out;
    return ok;
}
inline bool get(const JsonValue& value, Color& out) {
    std::array<f32, 4> numbers{};
    const bool ok = readNumbers(value, 4, numbers.data());
    out = ok ? Color{.r = numbers[0], .g = numbers[1], .b = numbers[2], .a = numbers[3]} : out;
    return ok;
}
inline bool get(const JsonValue& value, Rect& out) {
    std::array<f32, 4> numbers{};
    const bool ok = readNumbers(value, 4, numbers.data());
    out = ok ? Rect{.position = {numbers[0], numbers[1]}, .size = {numbers[2], numbers[3]}} : out;
    return ok;
}

// An enum by the name of its value.
template <typename E, usize N>
inline void putEnum(JsonWriter& json, std::string_view name, E value, E defaults,
                    const std::array<std::string_view, N>& names) {
    if (value != defaults && static_cast<usize>(value) < N) {
        json.key(name).string(names[static_cast<usize>(value)]);
    }
}

template <typename E, usize N>
inline bool getEnum(const JsonValue& value, E& out, const std::array<std::string_view, N>& names) {
    const std::optional<std::string_view> text = value.asString();
    if (!text) {
        return false;
    }
    const auto found = std::ranges::find(names, *text);
    if (found == names.end()) {
        return false;
    }
    out = static_cast<E>(found - names.begin());
    return true;
}

inline constexpr std::array<std::string_view, 3> kBlendNames{"Alpha", "Premultiplied", "Additive"};
inline constexpr std::array<std::string_view, 3> kAlignNames{"Left", "Center", "Right"};
inline constexpr std::array<std::string_view, 3> kAnimationModeNames{"Loop", "Once", "PingPong"};
inline constexpr std::array<std::string_view, 4> kOrientationNames{"Orthogonal", "Isometric", "Staggered",
                                                                   "Hexagonal"};
inline constexpr std::array<std::string_view, 2> kStaggerAxisNames{"X", "Y"};
inline constexpr std::array<std::string_view, 2> kStaggerIndexNames{"Odd", "Even"};

// A member of a component that is saved as it is, by name: the plain members of the codecs that also have
// assets.
template <typename T, typename V>
struct Plain {
    std::string_view name;
    V T::* member;
};

template <typename T, typename... Vs>
inline void putPlain(JsonWriter& json, const T& value, const T& defaults, const Plain<T, Vs>&... plain) {
    (put(json, plain.name, value.*plain.member, defaults.*plain.member), ...);
}

// Reads `member` if it is one of `plain`; Unknown if not.
template <typename T, typename... Vs>
inline SceneMember getPlain(std::string_view member, const JsonValue& value, T& target,
                            const Plain<T, Vs>&... plain) {
    SceneMember found = SceneMember::Unknown;
    const auto take = [&](const auto& one) {
        if (member != one.name) {
            return false;
        }
        found = result(get(value, target.*one.member));
        return true;
    };
    static_cast<void>((take(plain) || ...));
    return found;
}

// ---- assets, by their virtual paths
// -------------------------------------------------------------------------

template <typename T>
inline void putAsset(JsonWriter& json, std::string_view name, const assets::Asset<T>& asset,
                     const SceneWriteContext& context) {
    if (asset.isNull()) {
        return;
    }
    const std::string path = context.pathOf(asset);
    if (path.empty()) {
        TESERRA_LOG_WARN(LogCategory::Scene,
                         "The asset of '{}' has no path the scene can write: it is left out", name);
        return;
    }
    json.key(name).string(path);
}

template <typename T>
inline SceneMember getAsset(const JsonValue& value, assets::Asset<T>& out, const SceneReadContext& context) {
    const std::optional<std::string_view> path = value.asString();
    if (!path || path->empty()) {
        return SceneMember::Bad;
    }
    if (!context.hasAssets()) {
        TESERRA_LOG_WARN(LogCategory::Scene, "'{}' is an asset and readScene() was given no asset registry",
                         *path);
        return SceneMember::Bad;
    }
    out = context.load<T>(*path);
    return SceneMember::Read;
}

} // namespace teserra::scene::detail::members
