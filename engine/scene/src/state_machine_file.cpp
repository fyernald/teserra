#include <teserra/scene/state_machine_file.hpp>

#include <teserra/assets/json.hpp>
#include <teserra/core/log.hpp>
#include <teserra/core/profile.hpp>
#include <teserra/ecs/system_context.hpp>

#include <array>
#include <format>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>

namespace teserra::scene {

using assets::JsonValue;

namespace {

// The action a state names as `member`: nullptr when the member is missing, an error when it is not a name
// of `registry`.
Result<StateAction> readAction(const JsonValue& state, std::string_view member, const std::string& where,
                               const StateMachineRegistry& registry) {
    const JsonValue value = state[member];
    if (!value.exists()) {
        return StateAction{nullptr};
    }
    const std::optional<std::string_view> name = value.asString();
    if (!name) {
        return fail(ErrorCode::InvalidData, Module::Scene, "{}.{}: an action is named by a string, not {}",
                    where, member, value.typeName());
    }
    const StateAction action = registry.action(*name);
    if (action == nullptr) {
        return fail(ErrorCode::NotFound, Module::Scene, "{}.{}: there is no action '{}'", where, member,
                    *name);
    }
    return action;
}

// The state a transition names as `member`, or kAnyState for "*" where `anyAllowed`.
Result<u32> readState(const JsonValue& transition, std::string_view member, const std::string& where,
                      const StateMachineDef& def, bool anyAllowed) {
    const std::optional<std::string_view> name = transition[member].asString();
    if (!name) {
        return fail(ErrorCode::InvalidData, Module::Scene, "{}.{}: a state is named by a string", where,
                    member);
    }
    if (anyAllowed && *name == kAnyStateName) {
        return kAnyState;
    }
    const u32 state = def.find(*name);
    if (state == kAnyState) {
        return fail(ErrorCode::NotFound, Module::Scene, "{}.{}: there is no state '{}'", where, member,
                    *name);
    }
    return state;
}

Result<void> readStates(const JsonValue& states, const StateMachineRegistry& registry, StateMachineDef& def) {
    if (!states.isArray() || states.size() == 0) {
        return fail(ErrorCode::InvalidData, Module::Scene, "A state machine file has a list of \"states\"");
    }
    Result<void> result;
    usize index = 0;
    states.forEach([&](const JsonValue& state) {
        const std::string where = std::format("states[{}]", index++);
        const std::optional<std::string_view> name = state["name"].asString();
        if (!state.isObject() || !name || name->empty()) {
            result = fail(ErrorCode::InvalidData, Module::Scene, "{} has no \"name\"", where);
            return false;
        }
        if (*name == kAnyStateName) {
            result = fail(ErrorCode::InvalidData, Module::Scene, "{}: '{}' means every state and names none",
                          where, kAnyStateName);
            return false;
        }
        if (def.find(*name) != kAnyState) {
            result =
                fail(ErrorCode::InvalidData, Module::Scene, "{}: a second state named '{}'", where, *name);
            return false;
        }
        StateActions actions;
        const std::array members{std::pair{"onEnter", &actions.onEnter},
                                 std::pair{"onUpdate", &actions.onUpdate},
                                 std::pair{"onExit", &actions.onExit}};
        for (const auto& [member, target] : members) {
            Result<StateAction> action = readAction(state, member, where, registry);
            if (!action) {
                result = Unexpected(action.error());
                return false;
            }
            *target = *action;
        }
        def.addState(std::string(*name), actions);
        return true;
    });
    return result;
}

Result<void> readTransitions(const JsonValue& transitions, const StateMachineRegistry& registry,
                             StateMachineDef& def) {
    if (!transitions.exists()) {
        return {}; // a machine that only changes state on request()
    }
    if (!transitions.isArray()) {
        return fail(ErrorCode::InvalidData, Module::Scene, "A state machine's \"transitions\" are a list");
    }
    Result<void> result;
    usize index = 0;
    transitions.forEach([&](const JsonValue& transition) {
        const std::string where = std::format("transitions[{}]", index++);
        if (!transition.isObject()) {
            result = fail(ErrorCode::InvalidData, Module::Scene, "{} is not an object", where);
            return false;
        }
        const Result<u32> from = readState(transition, "from", where, def, true);
        const Result<u32> to = from ? readState(transition, "to", where, def, false) : from;
        if (!to) {
            result = Unexpected(to.error());
            return false;
        }
        const std::optional<std::string_view> name = transition["when"].asString();
        const StateCondition when = name ? registry.condition(*name) : nullptr;
        if (when == nullptr) {
            result = fail(ErrorCode::NotFound, Module::Scene, "{}.when: there is no condition '{}'", where,
                          name.value_or(""));
            return false;
        }
        def.addTransition(*from, *to, when);
        return true;
    });
    return result;
}

} // namespace

Result<StateMachineDef> parseStateMachine(std::string_view json, const StateMachineRegistry& registry) {
    Result<assets::JsonDocument> parsed = assets::JsonDocument::parse(std::as_bytes(std::span(json)));
    if (!parsed) {
        return fail(ErrorCode::InvalidData, Module::Scene, "A state machine file is JSON: {}",
                    parsed.error().message);
    }
    const JsonValue root = parsed->root();
    if (!root.isObject() || root["version"].asInt() != kStateMachineFileVersion) {
        return fail(ErrorCode::InvalidData, Module::Scene,
                    "A state machine file is an object with \"version\" {}", kStateMachineFileVersion);
    }
    StateMachineDef def;
    TESERRA_TRY(readStates(root["states"], registry, def));
    TESERRA_TRY(readTransitions(root["transitions"], registry, def));
    return def;
}

Result<StateMachineFile> StateMachineFileLoader::load(assets::AssetLoadContext& /*context*/,
                                                      std::span<const std::byte> bytes) {
    const Result<assets::JsonDocument> parsed = assets::JsonDocument::parse(bytes);
    if (!parsed) {
        return fail(ErrorCode::InvalidData, Module::Scene, "A state machine file is JSON: {}",
                    parsed.error().message);
    }
    if (!parsed->root().isObject() || !parsed->root()["states"].isArray()) {
        return fail(ErrorCode::InvalidData, Module::Scene, "A state machine file has a list of \"states\"");
    }
    return StateMachineFile{.json = std::string(reinterpret_cast<const char*>(bytes.data()), // NOLINT
                                                bytes.size())};
}

Result<void> StateMachineFileLoader::reload(assets::AssetLoadContext& context,
                                            std::span<const std::byte> bytes, StateMachineFile& asset) {
    Result<StateMachineFile> reloaded = load(context, bytes);
    if (!reloaded) {
        return Unexpected(reloaded.error()); // the asset keeps what it had
    }
    asset = std::move(*reloaded);
    return {};
}

void stateMachineSourceSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    const StateMachineRegistry* registry = context.resource<const StateMachineFunctions>().registry;
    if (registry == nullptr) {
        return; // the game has not named its functions yet; the files are read once it has
    }
    for (auto [entity, source, machine] : context.view<StateMachineSource, StateMachine>()) {
        if (!source.file.isReady() || (source.read && source.file.version() == source.readVersion)) {
            continue;
        }
        source.read = true;
        source.readVersion = source.file.version();
        Result<StateMachineDef> def = parseStateMachine(source.file.get().json, *registry);
        if (!def) {
            TESERRA_LOG_WARN(LogCategory::Scene, "The state machine file of entity {} was not used: {}",
                             entity.index(), def.error().message);
            continue;
        }
        machine.setDefinition(std::make_shared<const StateMachineDef>(std::move(*def)));
    }
}

} // namespace teserra::scene
