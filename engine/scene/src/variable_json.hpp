#pragma once

// Variables in JSON files: the value of a variable and a comparison of one, as dialogue, animator,
// variables and scene files write them. Private to the scene module.

#include <teserra/assets/json.hpp>
#include <teserra/assets/json_writer.hpp>
#include <teserra/scene/variables.hpp>

#include <optional>
#include <string>

namespace teserra::scene::detail {

/// A value as a file writes it: a boolean, an integer that fits an i32, another finite number (an f32) or a
/// string; nothing for anything else.
[[nodiscard]] std::optional<Variables::Value> variableFromJson(const assets::JsonValue& json);

/// Writes a value as variableFromJson() reads it back: a boolean, an integer, a number or a string.
void writeVariable(assets::JsonWriter& json, const Variables::Value& value);

/// A test of a variable as a file writes it: `{"var": "gold", "op": ">=", "value": 10}`.
struct VariableComparison {
    std::string variable;
    CompareOp op = CompareOp::Equal;
    Variables::Value value{true};
};

/// The comparison of an object with a "var", an "op" (==, !=, <, <=, > or >=) and a "value"; nothing when one
/// of them is missing or wrong.
[[nodiscard]] std::optional<VariableComparison> comparisonFromJson(const assets::JsonValue& json);

} // namespace teserra::scene::detail
