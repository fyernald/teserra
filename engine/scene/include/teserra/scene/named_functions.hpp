#pragma once

// The functions a data file may name: a designer writes "chase" in a behavior tree or a state machine file,
// the game maps it once to the function that chases. One table per kind of function, so a name in the wrong
// place is not found rather than called with the wrong arguments.
//
//   NamedFunctions<StateCondition> conditions;
//   conditions.add("playerNear", playerNear);
//   const StateCondition near = conditions.find("playerNear");   // nullptr for a name never added

#include <teserra/core/types.hpp>

#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <utility>

namespace teserra::scene {

/// Functions of one type, found by name. `Function` is a plain function pointer: a table holds no captures
/// that could outlive what they point at.
template <typename Function>
class NamedFunctions { // NOLINT(bugprone-exception-escape): the implicit move of the map may allocate
public:
    /// Makes `function` the one called `name`, in place of one added before under that name.
    void add(std::string name, Function function) { m_functions.insert_or_assign(std::move(name), function); }

    /// The function called `name`, or nullptr.
    [[nodiscard]] Function find(std::string_view name) const {
        const auto found = m_functions.find(name);
        return found != m_functions.end() ? found->second : nullptr;
    }

    /// How many functions have a name.
    [[nodiscard]] usize size() const noexcept { return m_functions.size(); }

private:
    std::map<std::string, Function, std::less<>> m_functions;
};

} // namespace teserra::scene
