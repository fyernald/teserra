#pragma once

// The variables a game keeps by name: quest flags, counters, the player's name, what a conversation set
// (docs/architecture/ecs.md#variables, #682). A Variables holds booleans, integers, floats and strings;
// dialogue conditions read it and dialogue effects write it, and variables_file.hpp saves it through user://.
//
//   Variables vars;
//   vars.set("metElder", true);
//   vars.set("gold", 12);
//   if (vars.getOr<i32>("gold", 0) >= 10 && vars.getOr<bool>("metElder", false)) { ... }
//   if (compareVariable(vars, "gold", CompareOp::AtLeast, 10)) { ... }      // the same check, as data

#include <teserra/core/types.hpp>

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

namespace teserra::scene {

/// How a condition compares a variable with a value.
enum class CompareOp : u8 {
    Equal,
    NotEqual,
    Less,
    AtMost,
    Greater,
    AtLeast
};

/// Named values of a game, a few typed values by name: a quest flag, a gold count, a name. A name holds one
/// type at a time, and setting it again replaces the value.
class Variables {
public:
    /// What a variable can hold.
    using Value = std::variant<bool, i32, f32, std::string>;

    /// Sets the variable `name` to a boolean, or replaces what it held.
    void set(std::string_view name, bool value) { setValue(name, Value{value}); }
    /// Sets the variable `name` to a whole number, or replaces what it held.
    void set(std::string_view name, i32 value) { setValue(name, Value{value}); }
    /// Sets the variable `name` to a number, or replaces what it held.
    void set(std::string_view name, f32 value) { setValue(name, Value{value}); }
    /// Sets the variable `name` to a text, or replaces what it held.
    void set(std::string_view name, std::string_view value) { setValue(name, Value{std::string(value)}); }
    /// Sets the variable `name` to a text, so that a string literal is a text and not a boolean.
    void set(std::string_view name, const char* value) { setValue(name, Value{std::string(value)}); }
    /// Sets the variable `name` to `value`, or replaces what it held. Replacing a number or a boolean
    /// allocates nothing.
    void setValue(std::string_view name, Value value);

    /// The variable `name` if it is set and holds a T (bool, i32, f32 or std::string).
    template <typename T>
    [[nodiscard]] std::optional<T> get(std::string_view name) const {
        const Value* found = find(name);
        const T* held = found != nullptr ? std::get_if<T>(found) : nullptr;
        if (held == nullptr) {
            return std::nullopt;
        }
        return *held;
    }
    /// The variable, or `fallback` for one that is not set or holds another type.
    template <typename T>
    [[nodiscard]] T getOr(std::string_view name, T fallback) const {
        return get<T>(name).value_or(std::move(fallback));
    }
    /// A numeric variable (an integer or a float) as a double.
    [[nodiscard]] std::optional<f64> number(std::string_view name) const;
    /// The value of the variable `name`, or nullptr if it is not set.
    [[nodiscard]] const Value* find(std::string_view name) const;
    /// Whether the variable `name` is set.
    [[nodiscard]] bool has(std::string_view name) const { return find(name) != nullptr; }
    /// Unsets the variable `name`, if it is set.
    void erase(std::string_view name);
    /// Unsets every variable.
    void clear() { m_values.clear(); }
    /// How many variables are set.
    [[nodiscard]] usize size() const noexcept { return m_values.size(); }

    /// Calls `function(name, value)` for every variable, in the order of the names.
    void forEach(const std::function<void(const std::string&, const Value&)>& function) const;

private:
    std::map<std::string, Value, std::less<>> m_values;
};

/// Whether the variable `name` compares to `value` as `op` says. A variable that is not set, or whose type
/// does not compare with `value` (a string with a number), makes every operator false except NotEqual.
/// Numbers (integers and floats) compare as numbers; booleans only with Equal and NotEqual; strings in byte
/// order.
[[nodiscard]] bool compareVariable(const Variables& variables, std::string_view name, CompareOp op,
                                   const Variables::Value& value);

/// The text of an operator as a file writes it: "==", "!=", "<", "<=", ">" and ">=".
[[nodiscard]] std::string_view compareOpName(CompareOp op) noexcept;
/// The operator written `text`, if it is one.
[[nodiscard]] std::optional<CompareOp> compareOpFromName(std::string_view text) noexcept;

/// `text` with every `{name}` replaced by the value of that variable (a number or a boolean as text); a name
/// that is not set is left as written, `{{` and `}}` are a brace.
[[nodiscard]] std::string interpolate(std::string_view text, const Variables& variables);

} // namespace teserra::scene
