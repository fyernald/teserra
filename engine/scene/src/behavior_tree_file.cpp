#include <teserra/scene/behavior_tree_file.hpp>

#include <teserra/assets/json.hpp>

#include <cmath>
#include <format>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace teserra::scene {

using assets::JsonValue;

void BehaviorRegistry::addAction(std::string name, BtAction function) {
    m_actions.insert_or_assign(std::move(name), function);
}

void BehaviorRegistry::addCondition(std::string name, BtCondition function) {
    m_conditions.insert_or_assign(std::move(name), function);
}

void BehaviorRegistry::addScore(std::string name, BtScore function) {
    m_scores.insert_or_assign(std::move(name), function);
}

BtAction BehaviorRegistry::action(std::string_view name) const {
    const auto found = m_actions.find(name);
    return found != m_actions.end() ? found->second : nullptr;
}

BtCondition BehaviorRegistry::condition(std::string_view name) const {
    const auto found = m_conditions.find(name);
    return found != m_conditions.end() ? found->second : nullptr;
}

BtScore BehaviorRegistry::score(std::string_view name) const {
    const auto found = m_scores.find(name);
    return found != m_scores.end() ? found->second : nullptr;
}

namespace {

constexpr int kMaxDepth = 64;

struct Parser {
    const BehaviorRegistry& registry;
    BehaviorTreeBuilder builder;

    Result<u32> node(const JsonValue& json, const std::string& where, int depth);
    Result<u32> child(const JsonValue& json, const std::string& where, int depth) {
        return node(json["child"], where + ".child", depth);
    }
    Result<std::vector<u32>> children(const JsonValue& json, const std::string& where, int depth);
};

Result<std::vector<u32>> Parser::children(const JsonValue& json, const std::string& where, int depth) {
    const JsonValue list = json["children"];
    if (!list.isArray() || list.size() == 0) {
        return fail(ErrorCode::InvalidData, Module::Scene,
                    "{}: \"children\" is a list with at least one node", where);
    }
    std::vector<u32> made;
    std::optional<Error> failure;
    usize position = 0;
    list.forEach([&](const JsonValue& one) {
        const std::string path = std::format("{}.children[{}]", where, position++);
        if (failure) {
            return;
        }
        Result<u32> built = node(one, path, depth + 1);
        if (!built) {
            failure = built.error();
            return;
        }
        made.push_back(*built);
    });
    if (failure) {
        return Unexpected(*failure);
    }
    return made;
}

Result<u32> Parser::node(const JsonValue& json, const std::string& where, int depth) {
    if (depth > kMaxDepth) {
        return fail(ErrorCode::InvalidData, Module::Scene, "{}: the tree is nested too deep", where);
    }
    const std::optional<std::string_view> type = json["type"].asString();
    if (!json.isObject() || !type) {
        return fail(ErrorCode::InvalidData, Module::Scene, "{} has no \"type\"", where);
    }
    const std::optional<std::string_view> name = json["name"].asString();

    if (*type == "action") {
        const BtAction function = name ? registry.action(*name) : nullptr;
        if (function == nullptr || !name) {
            return fail(ErrorCode::NotFound, Module::Scene, "{}: there is no action '{}'", where,
                        name.value_or(""));
        }
        return builder.action(function, std::string(*name));
    }
    if (*type == "condition") {
        const BtCondition function = name ? registry.condition(*name) : nullptr;
        if (function == nullptr || !name) {
            return fail(ErrorCode::NotFound, Module::Scene, "{}: there is no condition '{}'", where,
                        name.value_or(""));
        }
        return builder.condition(function, std::string(*name));
    }
    if (*type == "wait") {
        const std::optional<f64> seconds = json["seconds"].asNumber();
        if (!seconds || !std::isfinite(*seconds) || *seconds < 0.0) {
            return fail(ErrorCode::InvalidData, Module::Scene, "{}: a wait has \"seconds\", 0 or more",
                        where);
        }
        return builder.wait(static_cast<f32>(*seconds));
    }
    if (*type == "inverter" || *type == "repeater" || *type == "cooldown") {
        const std::optional<f64> number = json[*type == "repeater" ? "count" : "seconds"].asNumber();
        if (*type == "cooldown" && (!number || !std::isfinite(*number) || *number < 0.0)) {
            return fail(ErrorCode::InvalidData, Module::Scene, "{}: a cooldown has \"seconds\", 0 or more",
                        where);
        }
        if (*type == "repeater" && number && (*number < 0.0 || *number != std::floor(*number))) {
            return fail(ErrorCode::InvalidData, Module::Scene, "{}: a repeater's \"count\" is a whole number",
                        where);
        }
        Result<u32> inner = child(json, where, depth + 1);
        if (!inner) {
            return inner;
        }
        if (*type == "inverter") {
            return builder.inverter(*inner);
        }
        if (*type == "repeater") {
            return builder.repeater(*inner, number ? static_cast<u32>(*number) : 0U);
        }
        return builder.cooldown(*inner, static_cast<f32>(number.value_or(0.0)));
    }
    if (*type == "utility") {
        const JsonValue list = json["children"];
        if (!list.isArray() || list.size() == 0) {
            return fail(ErrorCode::InvalidData, Module::Scene,
                        "{}: \"children\" is a list of {{\"score\", \"node\"}}", where);
        }
        std::vector<BehaviorTreeBuilder::Scored> choices;
        std::optional<Error> failure;
        usize position = 0;
        list.forEach([&](const JsonValue& one) {
            const std::string path = std::format("{}.children[{}]", where, position++);
            if (failure) {
                return;
            }
            const std::optional<std::string_view> scoreName = one["score"].asString();
            const BtScore score = scoreName ? registry.score(*scoreName) : nullptr;
            if (score == nullptr) {
                failure = fail(ErrorCode::NotFound, Module::Scene, "{}: there is no score '{}'", path,
                               scoreName.value_or(""))
                              .value();
                return;
            }
            Result<u32> inner = node(one["node"], path + ".node", depth + 1);
            if (!inner) {
                failure = inner.error();
                return;
            }
            BehaviorTreeBuilder::Scored choice;
            choice.score = score;
            choice.node = *inner;
            choices.push_back(choice);
        });
        if (failure) {
            return Unexpected(*failure);
        }
        return builder.utility(std::span<const BehaviorTreeBuilder::Scored>(choices));
    }

    BtNodeType composite = BtNodeType::Sequence;
    BtParallelPolicy policy = BtParallelPolicy::AllSucceed;
    if (*type == "sequence") {
        composite = BtNodeType::Sequence;
    } else if (*type == "selector") {
        composite = BtNodeType::Selector;
    } else if (*type == "reactiveSequence") {
        composite = BtNodeType::ReactiveSequence;
    } else if (*type == "reactiveSelector") {
        composite = BtNodeType::ReactiveSelector;
    } else if (*type == "parallel") {
        composite = BtNodeType::Parallel;
        const std::optional<std::string_view> policyName = json["policy"].asString();
        if (policyName && *policyName == "anySucceeds") {
            policy = BtParallelPolicy::AnySucceeds;
        } else if (policyName && *policyName != "allSucceed") {
            return fail(ErrorCode::InvalidData, Module::Scene,
                        "{}: a parallel's \"policy\" is allSucceed or anySucceeds", where);
        }
    } else {
        return fail(ErrorCode::InvalidData, Module::Scene, "{} has the unknown type '{}'", where, *type);
    }
    Result<std::vector<u32>> inner = children(json, where, depth);
    if (!inner) {
        return Unexpected(inner.error());
    }
    if (composite == BtNodeType::Parallel && inner->size() > 32) {
        return fail(ErrorCode::InvalidData, Module::Scene, "{}: a parallel has at most 32 children", where);
    }
    return builder.composite(composite, std::span<const u32>(*inner), policy);
}

} // namespace

Result<BehaviorTreeDef> parseBehaviorTree(std::string_view json, const BehaviorRegistry& registry) {
    Result<assets::JsonDocument> parsed = assets::JsonDocument::parse(std::as_bytes(std::span(json)));
    if (!parsed) {
        return fail(ErrorCode::InvalidData, Module::Scene, "A behavior tree file is JSON: {}",
                    parsed.error().message);
    }
    const JsonValue root = parsed->root();
    if (!root.isObject() || root["version"].asInt() != kBehaviorTreeFileVersion || !root["root"].isObject()) {
        return fail(ErrorCode::InvalidData, Module::Scene,
                    "A behavior tree file is an object with \"version\" {} and a \"root\" node",
                    kBehaviorTreeFileVersion);
    }
    Parser parser{.registry = registry, .builder = {}};
    const Result<u32> top = parser.node(root["root"], "root", 0);
    if (!top) {
        return Unexpected(top.error());
    }
    return parser.builder.build(*top);
}

} // namespace teserra::scene
