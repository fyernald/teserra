#pragma once

// The members of a scene file codec (#662, #668): a member of a component written when it is not the default
// and read back, enums by name and assets by path. Private to the scene module: the codecs in
// scene_file_render.cpp and scene_file_audio.cpp share them.

#include <teserra/core/curve.hpp>
#include <teserra/core/log.hpp>
#include <teserra/scene/ease_names.hpp>
#include <teserra/scene/scene_file.hpp>
#include <teserra/scene/variables.hpp>

#include "scene_file_detail.hpp"
#include "variable_json.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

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
inline bool same(const Vec3& a, const Vec3& b) {
    return same(a.x, b.x) && same(a.y, b.y) && same(a.z, b.z);
}
inline bool same(const Quat& a, const Quat& b) {
    return same(a.x, b.x) && same(a.y, b.y) && same(a.z, b.z) && same(a.w, b.w);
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
inline void emit(JsonWriter& json, const Vec3& value) {
    writeNumbers(json, std::array{value.x, value.y, value.z});
}
inline void emit(JsonWriter& json, const Quat& value) {
    writeNumbers(json, std::array{value.x, value.y, value.z, value.w});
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
inline bool get(const JsonValue& value, Vec3& out) {
    std::array<f32, 3> numbers{};
    const bool ok = readNumbers(value, 3, numbers.data());
    out = ok ? Vec3{numbers[0], numbers[1], numbers[2]} : out;
    return ok;
}
inline bool get(const JsonValue& value, Quat& out) {
    std::array<f32, 4> numbers{};
    const bool ok = readNumbers(value, 4, numbers.data());
    if (ok) {
        out.x = numbers[0];
        out.y = numbers[1];
        out.z = numbers[2];
        out.w = numbers[3];
    }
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

// A member that may be missing (`out` keeps what it has), but must be valid when it is there.
template <typename T>
inline bool getOptional(const JsonValue& value, T& out) {
    return !value.exists() || get(value, out);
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

// A keyed curve as a list of keys {"t": time, "v": value, "ease": "QuadOut"}, as a clip file writes its keys;
// "ease" only when it is not Linear. Nothing is written for a curve without keys.
template <typename T>
inline void putCurve(JsonWriter& json, std::string_view name, const std::vector<CurveKey<T>>& keys) {
    if (keys.empty()) {
        return;
    }
    json.key(name).beginArray(JsonWriter::Layout::Expanded);
    for (const CurveKey<T>& key : keys) {
        json.beginObject(JsonWriter::Layout::Inline).key("t");
        emit(json, key.time);
        json.key("v");
        emit(json, key.value);
        if (key.ease != Ease::Linear) {
            json.key("ease").string(easeName(key.ease));
        }
        json.endObject();
    }
    json.endArray();
}

// Reads the keys putCurve() writes; their times must not go back. `out` is left as it was when the list is
// not valid.
template <typename T>
inline bool getCurve(const JsonValue& value, std::vector<CurveKey<T>>& out) {
    if (!value.isArray()) {
        return false;
    }
    std::vector<CurveKey<T>> keys;
    keys.reserve(value.size());
    bool ok = true;
    value.forEach([&](const JsonValue& entry) {
        CurveKey<T> key;
        ok = ok && get(entry["t"], key.time) && get(entry["v"], key.value) &&
             (keys.empty() || key.time >= keys.back().time);
        if (ok && entry["ease"].exists()) {
            const std::optional<std::string_view> name = entry["ease"].asString();
            const std::optional<Ease> curve = name ? easeFromName(*name) : std::nullopt;
            ok = curve.has_value();
            key.ease = curve.value_or(Ease::Linear);
        }
        keys.push_back(key);
    });
    if (ok) {
        out = std::move(keys);
    }
    return ok;
}

// A list of points as an array of [x, y] arrays; nothing is written for an empty list.
inline void putPoints(JsonWriter& json, std::string_view name, const std::vector<Vec2>& points) {
    if (points.empty()) {
        return;
    }
    json.key(name).beginArray(JsonWriter::Layout::Inline);
    for (const Vec2& point : points) {
        emit(json, point);
    }
    json.endArray();
}

// Reads the points putPoints() writes; `out` is left as it was when the list is not valid.
inline bool getPoints(const JsonValue& value, std::vector<Vec2>& out) {
    if (!value.isArray()) {
        return false;
    }
    std::vector<Vec2> points;
    points.reserve(value.size());
    bool ok = true;
    value.forEach([&](const JsonValue& entry) {
        Vec2 point{0.0F};
        ok = ok && get(entry, point);
        points.push_back(point);
    });
    if (ok) {
        out = std::move(points);
    }
    return ok;
}

inline constexpr std::array<std::string_view, 3> kBlendNames{"Alpha", "Premultiplied", "Additive"};
inline constexpr std::array<std::string_view, 3> kLineJoinNames{"Miter", "Bevel", "Round"};
inline constexpr std::array<std::string_view, 3> kLineCapNames{"Butt", "Square", "Round"};
inline constexpr std::array<std::string_view, 2> kLineTextureNames{"Stretch", "Tile"};
inline constexpr std::array<std::string_view, 3> kSubEmitterTriggerNames{"Birth", "Death", "Collision"};
inline constexpr std::array<std::string_view, 2> kParticleSimulationNames{"Cpu", "Gpu"};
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

// ---- variables, as an object of booleans, numbers and strings by name
// -----------------------------------------------

// Writes `variables` as the object `name`, or nothing when none is set.
inline void putVariables(JsonWriter& json, std::string_view name, const Variables& variables) {
    if (variables.size() == 0) {
        return;
    }
    json.key(name).beginObject(JsonWriter::Layout::Inline);
    variables.forEach([&json](const std::string& key, const Variables::Value& held) {
        json.key(key);
        writeVariable(json, held);
    });
    json.endObject();
}

// Reads an object of variables into `out`; false when it is not an object or a value is not a boolean, a
// number or a string (the other values are still read).
inline bool getVariables(const JsonValue& value, Variables& out) {
    if (!value.isObject()) {
        return false;
    }
    bool ok = true;
    value.forEachMember([&](std::string_view key, const JsonValue& member) {
        if (std::optional<Variables::Value> held = variableFromJson(member)) {
            out.setValue(key, std::move(*held));
        } else {
            ok = false;
        }
    });
    return ok;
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
