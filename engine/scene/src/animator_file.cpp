#include <teserra/scene/animator_file.hpp>

#include <teserra/assets/json.hpp>

#include "variable_json.hpp"

#include <cmath>
#include <format>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace teserra::scene {

using assets::JsonValue;

namespace {

Error bad(std::string_view where, std::string_view what) {
    return fail(ErrorCode::InvalidData, Module::Scene, "{}: {}", where, what).value();
}

// A state named by a transition: its id, kAnyAnimatorState for "*" where `any` allows it.
Result<u32> stateOf(const AnimatorDef& def, const JsonValue& json, const std::string& where, bool any) {
    const std::optional<std::string_view> name = json.asString();
    if (name && any && *name == kAnyAnimatorStateName) {
        return kAnyAnimatorState;
    }
    const u32 found = name ? def.find(*name) : kAnyAnimatorState;
    if (found == kAnyAnimatorState) {
        return fail(ErrorCode::InvalidData, Module::Scene, "{}: \"{}\" is not a state", where,
                    name.value_or(""));
    }
    return found;
}

Result<std::vector<AnimatorCondition>> conditionsOf(const JsonValue& json, const std::string& where) {
    std::vector<AnimatorCondition> conditions;
    if (!json.exists()) {
        return conditions; // none: the transition always holds
    }
    if (!json.isArray()) {
        return fail(ErrorCode::InvalidData, Module::Scene, "{}: \"when\" is a list of conditions", where);
    }
    std::optional<Error> failure;
    usize position = 0;
    json.forEach([&](const JsonValue& entry) {
        const std::string path = std::format("{}.when[{}]", where, position++);
        if (failure) {
            return;
        }
        std::optional<detail::VariableComparison> comparison = detail::comparisonFromJson(entry);
        if (!comparison) {
            failure =
                bad(path, "a condition has a \"var\", an \"op\" (==, !=, <, <=, > or >=) and a \"value\"");
            return;
        }
        const JsonValue consume = entry["consume"];
        const std::optional<bool> trigger = consume.asBool();
        if (consume.exists() && !trigger) {
            failure = bad(path, "\"consume\" is a boolean");
            return;
        }
        AnimatorCondition condition;
        condition.consume = trigger.value_or(false);
        if (condition.consume && !std::holds_alternative<bool>(comparison->value)) {
            failure = bad(path, "a consumed condition (a trigger) compares with a boolean");
            return;
        }
        condition.parameter = std::move(comparison->variable);
        condition.op = comparison->op;
        condition.value = std::move(comparison->value);
        conditions.push_back(std::move(condition));
    });
    if (failure) {
        return Unexpected(*failure);
    }
    return conditions;
}

Result<TransitionOptions> optionsOf(const JsonValue& json, const std::string& where) {
    TransitionOptions options;
    if (const JsonValue blend = json["blendSeconds"]; blend.exists()) {
        const std::optional<f64> seconds = blend.asNumber();
        if (!seconds || !std::isfinite(*seconds) || *seconds < 0.0) {
            return fail(ErrorCode::InvalidData, Module::Scene, "{}: \"blendSeconds\" is 0 or more", where);
        }
        options.blendSeconds = static_cast<f32>(*seconds);
    }
    if (const JsonValue wait = json["waitForEnd"]; wait.exists()) {
        const std::optional<bool> flag = wait.asBool();
        if (!flag) {
            return fail(ErrorCode::InvalidData, Module::Scene, "{}: \"waitForEnd\" is a boolean", where);
        }
        options.waitForEnd = *flag;
    }
    return options;
}

} // namespace

Result<AnimatorDef> parseAnimatorDef(std::string_view json, const AnimatorClips& clips) {
    Result<assets::JsonDocument> parsed = assets::JsonDocument::parse(std::as_bytes(std::span(json)));
    if (!parsed) {
        return fail(ErrorCode::InvalidData, Module::Scene, "An animator file is JSON: {}",
                    parsed.error().message);
    }
    const JsonValue root = parsed->root();
    if (!root.isObject() || root["version"].asInt() != kAnimatorFileVersion || !root["states"].isArray() ||
        root["states"].size() == 0) {
        return fail(ErrorCode::InvalidData, Module::Scene,
                    "An animator file is an object with \"version\" {} and a list of \"states\"",
                    kAnimatorFileVersion);
    }
    const JsonValue transitions = root["transitions"];
    if (transitions.exists() && !transitions.isArray()) {
        return fail(ErrorCode::InvalidData, Module::Scene, "\"transitions\" is a list");
    }

    AnimatorDef def;
    std::optional<Error> failure;
    usize position = 0;
    root["states"].forEach([&](const JsonValue& state) {
        const std::string where = std::format("states[{}]", position++);
        if (failure) {
            return;
        }
        const std::optional<std::string_view> name = state["name"].asString();
        if (!name || name->empty() || *name == kAnyAnimatorStateName) {
            failure = bad(where, "a state has a \"name\" (not \"*\")");
            return;
        }
        if (def.find(*name) != kAnyAnimatorState) {
            failure = fail(ErrorCode::InvalidData, Module::Scene, "{}: there are two states called '{}'",
                           where, *name)
                          .value();
            return;
        }
        const std::optional<std::string_view> clipName = state["clip"].asString();
        const auto clip = clipName ? clips.find(*clipName) : clips.end();
        if (clip == clips.end() || clip->second == nullptr) {
            failure = fail(ErrorCode::NotFound, Module::Scene, "{}: \"clip\" names no clip ('{}')", where,
                           clipName.value_or(""))
                          .value();
            return;
        }
        f32 speed = 1.0F;
        if (const JsonValue value = state["speed"]; value.exists()) {
            const std::optional<f64> number = value.asNumber();
            if (!number || !std::isfinite(*number)) {
                failure = bad(where, "\"speed\" is a number");
                return;
            }
            speed = static_cast<f32>(*number);
        }
        static_cast<void>(def.addState(std::string(*name), clip->second, speed));
    });
    if (failure) {
        return Unexpected(*failure);
    }

    position = 0;
    transitions.forEach([&](const JsonValue& transition) {
        const std::string where = std::format("transitions[{}]", position++);
        if (failure) {
            return;
        }
        Result<u32> from = stateOf(def, transition["from"], where + ".from", true);
        if (!from) {
            failure = from.error();
            return;
        }
        Result<u32> to = stateOf(def, transition["to"], where + ".to", false);
        if (!to) {
            failure = to.error();
            return;
        }
        Result<std::vector<AnimatorCondition>> conditions = conditionsOf(transition["when"], where);
        if (!conditions) {
            failure = conditions.error();
            return;
        }
        Result<TransitionOptions> options = optionsOf(transition, where);
        if (!options) {
            failure = options.error();
            return;
        }
        def.addTransition(*from, *to, std::move(*conditions), *options);
    });
    if (failure) {
        return Unexpected(*failure);
    }
    return def;
}

} // namespace teserra::scene
