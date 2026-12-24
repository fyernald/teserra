#include <teserra/scene/variables.hpp>

#include <array>
#include <format>
#include <utility>

namespace teserra::scene {

void Variables::setValue(std::string_view name, Value value) {
    // A name that is set already is found without making a string of it, so setting it again (a parameter
    // every frame) allocates nothing.
    if (const auto found = m_values.find(name); found != m_values.end()) {
        found->second = std::move(value);
        return;
    }
    m_values.emplace(std::string(name), std::move(value));
}

const Variables::Value* Variables::find(std::string_view name) const {
    const auto found = m_values.find(name);
    return found != m_values.end() ? &found->second : nullptr;
}

std::optional<f64> Variables::number(std::string_view name) const {
    const Value* found = find(name);
    if (found == nullptr) {
        return std::nullopt;
    }
    if (const i32* integer = std::get_if<i32>(found)) {
        return static_cast<f64>(*integer);
    }
    if (const f32* real = std::get_if<f32>(found)) {
        return static_cast<f64>(*real);
    }
    return std::nullopt;
}

void Variables::erase(std::string_view name) {
    if (const auto found = m_values.find(name); found != m_values.end()) {
        m_values.erase(found);
    }
}

void Variables::forEach(const std::function<void(const std::string&, const Value&)>& function) const {
    for (const auto& [name, value] : m_values) {
        function(name, value);
    }
}

namespace {

std::optional<f64> asNumber(const Variables::Value& value) {
    if (const i32* integer = std::get_if<i32>(&value)) {
        return static_cast<f64>(*integer);
    }
    if (const f32* real = std::get_if<f32>(&value)) {
        return static_cast<f64>(*real);
    }
    return std::nullopt;
}

template <typename T>
bool order(const T& left, CompareOp op, const T& right) {
    switch (op) {
        case CompareOp::Equal:
            return left == right;
        case CompareOp::NotEqual:
            return left != right;
        case CompareOp::Less:
            return left < right;
        case CompareOp::AtMost:
            return left <= right;
        case CompareOp::Greater:
            return left > right;
        case CompareOp::AtLeast:
            return left >= right;
    }
    return false;
}

} // namespace

bool compareVariable(const Variables& variables, std::string_view name, CompareOp op,
                     const Variables::Value& value) {
    const Variables::Value* held = variables.find(name);
    if (held == nullptr) {
        return op == CompareOp::NotEqual;
    }
    if (const std::optional<f64> left = asNumber(*held)) {
        if (const std::optional<f64> right = asNumber(value)) {
            return order(*left, op, *right);
        }
        return op == CompareOp::NotEqual;
    }
    if (const bool* left = std::get_if<bool>(held)) {
        const bool* right = std::get_if<bool>(&value);
        if (right == nullptr) {
            return op == CompareOp::NotEqual;
        }
        if (op == CompareOp::Equal) {
            return *left == *right;
        }
        return op == CompareOp::NotEqual && *left != *right; // booleans have no order
    }
    const std::string* left = std::get_if<std::string>(held);
    const std::string* right = std::get_if<std::string>(&value);
    if (left == nullptr || right == nullptr) {
        return op == CompareOp::NotEqual;
    }
    return order(*left, op, *right);
}

namespace {

constexpr std::array<std::string_view, 6> kOpNames{"==", "!=", "<", "<=", ">", ">="};

} // namespace

std::string_view compareOpName(CompareOp op) noexcept {
    return kOpNames[static_cast<usize>(op)];
}

std::optional<CompareOp> compareOpFromName(std::string_view text) noexcept {
    for (usize index = 0; index < kOpNames.size(); ++index) {
        if (kOpNames[index] == text) {
            return static_cast<CompareOp>(index);
        }
    }
    return std::nullopt;
}

std::string interpolate(std::string_view text, const Variables& variables) {
    std::string result;
    result.reserve(text.size());
    for (usize index = 0; index < text.size(); ++index) {
        const char c = text[index];
        if (c == '{' && index + 1 < text.size() && text[index + 1] == '{') {
            result += '{';
            ++index;
        } else if (c == '}' && index + 1 < text.size() && text[index + 1] == '}') {
            result += '}';
            ++index;
        } else if (c == '{') {
            const usize close = text.find('}', index + 1);
            const Variables::Value* value = close != std::string_view::npos
                                                ? variables.find(text.substr(index + 1, close - index - 1))
                                                : nullptr;
            if (value == nullptr) {
                result += c; // not a variable: the text stays as written
                continue;
            }
            std::visit(
                [&result](const auto& held) {
                    using T = std::decay_t<decltype(held)>;
                    if constexpr (std::is_same_v<T, std::string>) {
                        result += held;
                    } else if constexpr (std::is_same_v<T, bool>) {
                        result += held ? "true" : "false";
                    } else {
                        result += std::format("{}", held);
                    }
                },
                *value);
            index = close;
        } else {
            result += c;
        }
    }
    return result;
}

} // namespace teserra::scene
