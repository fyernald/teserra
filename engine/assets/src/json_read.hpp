#pragma once

// Members of JSON objects read with the errors of the assets module's loaders: a wrong type or a value out of
// range names the member and the context ("layer 'ground': 'width' must be an integer, not string"). Shared
// by the loaders of JSON source formats (Tiled maps, glTF models). Private to teserra_assets.

#include <teserra/assets/json.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>

#include <format>
#include <limits>
#include <optional>
#include <string>
#include <string_view>

namespace teserra::assets::detail {

/// An InvalidData error of the assets module: "<context>: <message>".
[[nodiscard]] inline Error invalid(std::string_view context, std::string_view message) {
    return Error{.code = ErrorCode::InvalidData,
                 .module = Module::Assets,
                 .message = std::format("{}: {}", context, message)};
}

/// An Unsupported error of the assets module: "<context>: <message>".
[[nodiscard]] inline Error unsupported(std::string_view context, std::string_view message) {
    return Error{.code = ErrorCode::Unsupported,
                 .module = Module::Assets,
                 .message = std::format("{}: {}", context, message)};
}

/// An integer member in [min, max]; `fallback` when it is missing and optional.
[[nodiscard]] inline Result<i64> readInt(JsonValue object, std::string_view key, std::string_view context,
                                         i64 min, i64 max, std::optional<i64> fallback = std::nullopt) {
    const JsonValue value = object[key];
    if (!value.exists() && fallback) {
        return *fallback;
    }
    const std::optional<i64> number = value.asInt();
    if (!number) {
        return Unexpected(
            invalid(context, std::format("'{}' must be an integer, not {}", key, value.typeName())));
    }
    if (*number < min || *number > max) {
        return Unexpected(
            invalid(context, std::format("'{}' is {}, outside [{}, {}]", key, *number, min, max)));
    }
    return *number;
}

/// A count: an integer member from `min` to the largest i32.
[[nodiscard]] inline Result<u32> readCount(JsonValue object, std::string_view key, std::string_view context,
                                           i64 min, std::optional<i64> fallback = std::nullopt) {
    TESERRA_TRY_ASSIGN(const i64 value,
                       readInt(object, key, context, min, std::numeric_limits<i32>::max(), fallback));
    return static_cast<u32>(value);
}

/// A number member as f32; `fallback` when it is missing.
[[nodiscard]] inline Result<f32> readNumber(JsonValue object, std::string_view key, std::string_view context,
                                            f32 fallback) {
    const JsonValue value = object[key];
    if (!value.exists()) {
        return fallback;
    }
    const std::optional<f64> number = value.asNumber();
    if (!number) {
        return Unexpected(
            invalid(context, std::format("'{}' must be a number, not {}", key, value.typeName())));
    }
    return static_cast<f32>(*number);
}

/// A string member; `fallback` when it is missing and optional.
[[nodiscard]] inline Result<std::string> readString(JsonValue object, std::string_view key,
                                                    std::string_view context,
                                                    std::optional<std::string_view> fallback = std::nullopt) {
    const JsonValue value = object[key];
    if (!value.exists() && fallback) {
        return std::string(*fallback);
    }
    const std::optional<std::string_view> text = value.asString();
    if (!text) {
        return Unexpected(
            invalid(context, std::format("'{}' must be a string, not {}", key, value.typeName())));
    }
    return std::string(*text);
}

/// A boolean member; `fallback` when it is missing.
[[nodiscard]] inline Result<bool> readBool(JsonValue object, std::string_view key, std::string_view context,
                                           bool fallback) {
    const JsonValue value = object[key];
    if (!value.exists()) {
        return fallback;
    }
    const std::optional<bool> flag = value.asBool();
    if (!flag) {
        return Unexpected(
            invalid(context, std::format("'{}' must be a boolean, not {}", key, value.typeName())));
    }
    return *flag;
}

/// Visits the elements of an optional array member, stopping at the first error.
template <typename F>
[[nodiscard]] inline Result<void> forEachIn(JsonValue object, std::string_view key, std::string_view context,
                                            F&& visit) {
    const JsonValue array = object[key];
    if (!array.exists()) {
        return {};
    }
    if (!array.isArray()) {
        return Unexpected(
            invalid(context, std::format("'{}' must be an array, not {}", key, array.typeName())));
    }
    Result<void> result;
    array.forEach([&](JsonValue element) {
        result = visit(element);
        return result.has_value();
    });
    return result;
}

} // namespace teserra::assets::detail
