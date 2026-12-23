#pragma once

// State machines from JSON (docs/architecture/ecs.md#state-machines, #680, part of #606): a designer edits
// the states and transitions in a `.tfsm` file, the game supplies the functions. Actions and conditions are
// named in the file and looked up in a StateMachineRegistry that the game fills once.
//
//   {"version": 1,
//    "states": [{"name": "Idle", "onUpdate": "look"},
//               {"name": "Chase", "onEnter": "startRun", "onUpdate": "follow"},
//               {"name": "Attack", "onEnter": "swing"}],
//    "transitions": [{"from": "Idle", "to": "Chase", "when": "playerNear"},
//                    {"from": "Chase", "to": "Attack", "when": "playerInReach"},
//                    {"from": "*", "to": "Idle", "when": "playerGone"}]}
//
//   StateMachineRegistry registry;
//   registry.addAction("look", look);
//   registry.addCondition("playerNear", playerNear);
//   const Result<StateMachineDef> def = parseStateMachine(text, registry);
//
// The file builds the same StateMachineDef as code: the first state is the one a machine starts in, and the
// transitions are tested in the file's order. Needs the assets module (JSON).

#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/scene/named_functions.hpp>
#include <teserra/scene/state_machine.hpp>

#include <string>
#include <string_view>

namespace teserra::scene {

/// The "version" a state machine file must have.
inline constexpr i64 kStateMachineFileVersion = 1;
/// The "from" of a transition in a state machine file that leaves every state (kAnyState).
inline constexpr std::string_view kAnyStateName = "*";

/// The functions a state machine file may name.
class StateMachineRegistry { // NOLINT(bugprone-exception-escape): the implicit move of the tables may
                             // allocate
public:
    /// Makes `function` the action that files call `name`, for a state's onEnter, onUpdate or onExit.
    void addAction(std::string name, StateAction function) { m_actions.add(std::move(name), function); }
    /// Makes `function` the condition that files call `name`, for a transition's "when".
    void addCondition(std::string name, StateCondition function) {
        m_conditions.add(std::move(name), function);
    }

    /// The action called `name`, or nullptr.
    [[nodiscard]] StateAction action(std::string_view name) const { return m_actions.find(name); }
    /// The condition called `name`, or nullptr.
    [[nodiscard]] StateCondition condition(std::string_view name) const { return m_conditions.find(name); }

private:
    NamedFunctions<StateAction> m_actions;
    NamedFunctions<StateCondition> m_conditions;
};

/// Reads a state machine file. A state has a "name" and may name its "onEnter", "onUpdate" and "onExit"
/// actions; a transition has a "from" (a state's name, or "*" for every state), a "to" and a "when"
/// condition. Errors, with the place in the file (`states[1].onEnter`, `transitions[0].to`): not a JSON
/// object of version 1, no states, a state without a name, with the name of another or called "*", a member
/// of the wrong type, a "from" or "to" that names no state, an action or condition that is not in `registry`.
[[nodiscard]] Result<StateMachineDef> parseStateMachine(std::string_view json,
                                                        const StateMachineRegistry& registry);

} // namespace teserra::scene
