#include "variable_json.hpp"

#include <cmath>
#include <limits>
#include <type_traits>
#include <variant>

namespace teserra::scene::detail {

std::optional<Variables::Value> variableFromJson(const assets::JsonValue& json) {
    if (const std::optional<bool> flag = json.asBool()) {
        return Variables::Value{*flag};
    }
    if (const std::optional<i64> integer = json.asInt(); integer &&
                                                         *integer >= std::numeric_limits<i32>::min() &&
                                                         *integer <= std::numeric_limits<i32>::max()) {
        return Variables::Value{static_cast<i32>(*integer)};
    }
    if (const std::optional<f64> number = json.asNumber(); number && std::isfinite(*number)) {
        return Variables::Value{static_cast<f32>(*number)};
    }
    if (const std::optional<std::string_view> text = json.asString()) {
        return Variables::Value{std::string(*text)};
    }
    return std::nullopt;
}

void writeVariable(assets::JsonWriter& json, const Variables::Value& value) {
    std::visit(
        [&json](const auto& held) {
            using T = std::decay_t<decltype(held)>;
            if constexpr (std::is_same_v<T, bool>) {
                json.boolean(held);
            } else if constexpr (std::is_same_v<T, i32>) {
                json.integer(held);
            } else if constexpr (std::is_same_v<T, f32>) {
                // A float with no fraction may read back as an integer: use number() for either.
                json.number(static_cast<f64>(held));
            } else {
                json.string(held);
            }
        },
        value);
}

std::optional<VariableComparison> comparisonFromJson(const assets::JsonValue& json) {
    const std::optional<std::string_view> variable = json["var"].asString();
    const std::optional<std::string_view> opText = json["op"].asString();
    const std::optional<CompareOp> op = opText ? compareOpFromName(*opText) : std::nullopt;
    std::optional<Variables::Value> value = variableFromJson(json["value"]);
    if (!variable || !op || !value) {
        return std::nullopt;
    }
    return VariableComparison{.variable = std::string(*variable), .op = *op, .value = std::move(*value)};
}

} // namespace teserra::scene::detail
