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
//
// As an asset, the file reloads while the game runs and a machine with a StateMachineSource follows it. The
// functions it names come from the StateMachineFunctions resource of the scene, which the game points at its
// registry before the file loads:
//
//   static StateMachineRegistry registry = makeGuardFunctions();
//   level.world().resource<StateMachineFunctions>().registry = &registry;
//   level.add<StateMachine>(guard);
//   level.add<StateMachineSource>(guard, {.file =
//   app.assets().load<StateMachineFile>("assets://guard.tfsm")});

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/scene/named_functions.hpp>
#include <teserra/scene/state_machine.hpp>

#include <array>
#include <span>
#include <string>
#include <string_view>

namespace teserra::ecs {
class SystemContext;
}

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

/// The text of a state machine file as an asset (`*.tfsm`), so that the registry reloads it when the file
/// changes and `version()` tells that it did.
struct StateMachineFile {
    /// The text of the file, JSON.
    std::string json;
};

/// Loads state machine files (`.tfsm`) as StateMachineFile assets: the text, which must be a JSON object with
/// a list of states. The file is read into a StateMachineDef by stateMachineSourceSystem(), against the
/// scene's StateMachineFunctions, so that a function the game registers later is found. Registered by
/// registerSceneAssetLoaders().
class StateMachineFileLoader final : public assets::AssetLoader<StateMachineFile> {
public:
    /// The name of the asset type in logs.
    [[nodiscard]] std::string_view typeName() const override { return "StateMachineFile"; }
    /// The file extensions it loads: `tfsm`.
    [[nodiscard]] std::span<const std::string_view> extensions() const override { return kExtensions; }
    /// Keeps the text of a state machine file; an error for text that is not a JSON object with states.
    [[nodiscard]] Result<StateMachineFile> load(assets::AssetLoadContext& context,
                                                std::span<const std::byte> bytes) override;
    /// Hot reload: a changed file replaces the text in place; one that does not read leaves the old one.
    [[nodiscard]] Result<void> reload(assets::AssetLoadContext& context, std::span<const std::byte> bytes,
                                      StateMachineFile& asset) override;

private:
    static constexpr std::array<std::string_view, 1> kExtensions{"tfsm"};
};

/// The functions that the state machine files of a scene may name: a resource of every scene, which the
/// game points at a registry of its own (it must outlive the scene). Without one, files are not read.
struct StateMachineFunctions {
    /// The actions and conditions, by the names the files give them.
    const StateMachineRegistry* registry = nullptr;
};

/// Gives the StateMachine of its entity the definition of a state machine file, and again each time the
/// file changes (StateMachine::setDefinition(), so the machine goes on in the state of the same name). A
/// file that does not read is logged and leaves the definition that runs. Saved in scene files with its
/// file's path.
struct StateMachineSource {
    /// The file.
    assets::Asset<StateMachineFile> file{};
    /// For the system: the version of `file` the machine's definition was read from.
    u32 readVersion = 0;
    /// For the system: whether `file` was read yet.
    bool read = false;
};

/// The name stateMachineSourceSystem() is registered under, in PreUpdate.
inline constexpr std::string_view kStateMachineSourceSystemName = "teserra.state_machine_sources";

/// Reads the file of every StateMachineSource whose entity has a StateMachine, when it is ready and when
/// it changed, with the functions of the scene's StateMachineFunctions. Registered by Scene in PreUpdate,
/// so the game's state machine system sees the new definition the same frame.
void stateMachineSourceSystem(ecs::SystemContext& context);

} // namespace teserra::scene

TESERRA_COMPONENT(teserra::scene::StateMachineSource, "StateMachineSource");
