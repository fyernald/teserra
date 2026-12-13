#include <teserra/scene/dialogue.hpp>

#include <teserra/assets/json.hpp>
#include <teserra/core/log.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>

namespace teserra::scene {

using assets::JsonValue;

bool DialogueCondition::evaluate(const Variables& variables) const {
    switch (kind) {
        case Kind::Compare:
            return compareVariable(variables, variable, op, value);
        case Kind::All:
            return std::ranges::all_of(children,
                                       [&](const DialogueCondition& one) { return one.evaluate(variables); });
        case Kind::Any:
            return std::ranges::any_of(children,
                                       [&](const DialogueCondition& one) { return one.evaluate(variables); });
        case Kind::Not:
            return children.empty() || !children.front().evaluate(variables);
    }
    return false;
}

u32 DialogueDef::find(std::string_view id) const noexcept {
    for (usize index = 0; index < m_nodes.size(); ++index) {
        if (m_nodes[index].id == id) {
            return static_cast<u32>(index);
        }
    }
    return kDialogueEnd;
}

namespace {

constexpr int kMaxConditionDepth = 16;

std::optional<Variables::Value> valueOf(const JsonValue& json) {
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

Result<DialogueCondition> parseCondition(const JsonValue& json, std::string_view where, int depth) {
    if (!json.isObject() || depth > kMaxConditionDepth) {
        return fail(ErrorCode::InvalidData, Module::Scene, "{}: a condition is an object (and not too deep)",
                    where);
    }
    DialogueCondition condition;
    for (const auto& [key, kind] :
         {std::pair{"all", DialogueCondition::Kind::All}, std::pair{"any", DialogueCondition::Kind::Any},
          std::pair{"not", DialogueCondition::Kind::Not}}) {
        const JsonValue list = json[key];
        if (!list.exists()) {
            continue;
        }
        condition.kind = kind;
        const bool single = kind == DialogueCondition::Kind::Not;
        if (single ? !list.isObject() : !list.isArray()) {
            return fail(ErrorCode::InvalidData, Module::Scene, "{}: \"{}\" takes {}", where, key,
                        single ? "a condition" : "a list of conditions");
        }
        Result<DialogueCondition> bad = DialogueCondition{};
        const auto one = [&](const JsonValue& child) {
            if (!bad) {
                return;
            }
            Result<DialogueCondition> parsed = parseCondition(child, where, depth + 1);
            if (!parsed) {
                bad = Unexpected(parsed.error());
                return;
            }
            condition.children.push_back(std::move(*parsed));
        };
        if (single) {
            one(list);
        } else {
            list.forEach([&](const JsonValue& child) { one(child); });
        }
        if (!bad) {
            return Unexpected(bad.error());
        }
        return condition;
    }
    const std::optional<std::string_view> variable = json["var"].asString();
    const std::optional<std::string_view> opText = json["op"].asString();
    const std::optional<CompareOp> op = opText ? compareOpFromName(*opText) : std::nullopt;
    const std::optional<Variables::Value> value = valueOf(json["value"]);
    if (!variable || !op || !value) {
        return fail(ErrorCode::InvalidData, Module::Scene,
                    "{}: a comparison has a \"var\", an \"op\" (==, !=, <, <=, > or >=) and a \"value\"",
                    where);
    }
    condition.variable = std::string(*variable);
    condition.op = *op;
    condition.value = *value;
    return condition;
}

} // namespace

Result<DialogueDef> DialogueDef::parse(std::string_view json) {
    Result<assets::JsonDocument> parsed = assets::JsonDocument::parse(std::as_bytes(std::span(json)));
    if (!parsed) {
        return fail(ErrorCode::InvalidData, Module::Scene, "A dialogue file is JSON: {}",
                    parsed.error().message);
    }
    const JsonValue root = parsed->root();
    if (!root.isObject() || root["version"].asInt() != kDialogueFileVersion || !root["nodes"].isObject() ||
        !root["start"].isString()) {
        return fail(ErrorCode::InvalidData, Module::Scene,
                    "A dialogue file is an object with \"version\" {}, a \"start\" and its \"nodes\"",
                    kDialogueFileVersion);
    }

    DialogueDef def;
    // The nodes first, so that a node can lead to one that comes later in the file.
    root["nodes"].forEachMember([&](std::string_view id, const JsonValue&) {
        DialogueNode made; // assigned, not listed: a node has many members
        made.id = std::string(id);
        def.m_nodes.push_back(std::move(made));
    });
    const auto target = [&](const JsonValue& value, std::string_view where, bool required) -> Result<u32> {
        if (!value.exists()) {
            if (required) {
                return fail(ErrorCode::InvalidData, Module::Scene, "{}: a target is missing", where);
            }
            return kDialogueEnd; // no `next` ends the conversation
        }
        const std::optional<std::string_view> id = value.asString();
        if (!id) {
            return fail(ErrorCode::InvalidData, Module::Scene, "{}: a target is the id of a node", where);
        }
        const u32 found = def.find(*id);
        if (found == kDialogueEnd) {
            return fail(ErrorCode::InvalidData, Module::Scene, "{}: there is no node '{}'", where, *id);
        }
        return found;
    };

    std::optional<Error> failure;
    usize position = 0;
    root["nodes"].forEachMember([&](std::string_view id, const JsonValue& body) {
        DialogueNode& node = def.m_nodes[position++];
        if (failure) {
            return;
        }
        const std::string where = std::format("Dialogue node '{}'", id);
        const auto record = [&](Error error) { failure = std::move(error); };
        const std::optional<std::string_view> type = body["type"].asString();
        if (!body.isObject() || !type) {
            record(fail(ErrorCode::InvalidData, Module::Scene, "{} has no \"type\"", where).value());
            return;
        }
        if (*type == "line") {
            node.type = DialogueNode::Type::Line;
            node.speaker = std::string(body["speaker"].asString().value_or(""));
            const std::optional<std::string_view> text = body["text"].asString();
            if (!text) {
                record(fail(ErrorCode::InvalidData, Module::Scene, "{} has no \"text\"", where).value());
                return;
            }
            node.text = std::string(*text);
            Result<u32> next = target(body["next"], where, false);
            if (!next) {
                record(next.error());
                return;
            }
            node.next = *next;
        } else if (*type == "choice") {
            node.type = DialogueNode::Type::Choice;
            if (!body["options"].isArray() || body["options"].size() == 0) {
                record(fail(ErrorCode::InvalidData, Module::Scene, "{} needs a list of \"options\"", where)
                           .value());
                return;
            }
            body["options"].forEach([&](const JsonValue& option) {
                if (failure) {
                    return;
                }
                DialogueOption made;
                const std::optional<std::string_view> text = option["text"].asString();
                Result<u32> next = target(option["next"], where, false);
                if (!text || !next) {
                    record(!text ? fail(ErrorCode::InvalidData, Module::Scene,
                                        "{}: an option has no \"text\"", where)
                                       .value()
                                 : next.error());
                    return;
                }
                made.text = std::string(*text);
                made.next = *next;
                if (option["if"].exists()) {
                    Result<DialogueCondition> condition = parseCondition(option["if"], where, 0);
                    if (!condition) {
                        record(condition.error());
                        return;
                    }
                    made.condition = std::move(*condition);
                }
                node.options.push_back(std::move(made));
            });
        } else if (*type == "set") {
            node.type = DialogueNode::Type::Set;
            const std::optional<std::string_view> variable = body["var"].asString();
            const bool adds = body["add"].exists();
            const std::optional<Variables::Value> value = valueOf(adds ? body["add"] : body["value"]);
            if (!variable || !value || (adds && std::holds_alternative<bool>(*value)) ||
                (adds && std::holds_alternative<std::string>(*value))) {
                record(fail(ErrorCode::InvalidData, Module::Scene,
                            "{} sets a \"var\" to a \"value\", or adds a number with \"add\"", where)
                           .value());
                return;
            }
            node.variable = std::string(*variable);
            node.value = *value;
            node.add = adds;
            Result<u32> next = target(body["next"], where, false);
            if (!next) {
                record(next.error());
                return;
            }
            node.next = *next;
        } else if (*type == "branch") {
            node.type = DialogueNode::Type::Branch;
            Result<DialogueCondition> condition = parseCondition(body["if"], where, 0);
            Result<u32> then = target(body["then"], where, false);
            Result<u32> otherwise = target(body["else"], where, false);
            if (!condition || !then || !otherwise) {
                record(!condition ? condition.error() : !then ? then.error() : otherwise.error());
                return;
            }
            node.condition = std::move(*condition);
            node.next = *then;
            node.otherwise = *otherwise;
        } else if (*type == "end") {
            node.type = DialogueNode::Type::End;
        } else {
            record(fail(ErrorCode::InvalidData, Module::Scene, "{} has the unknown type '{}'", where, *type)
                       .value());
        }
    });
    if (failure) {
        return Unexpected(*failure);
    }
    def.m_start = def.find(root["start"].asString().value_or(""));
    if (def.m_start == kDialogueEnd) {
        return fail(ErrorCode::InvalidData, Module::Scene,
                    "The dialogue starts at a node that does not exist");
    }
    return def;
}

// ---- DialogueRunner --------------------------------------------------------------------------------------

const DialogueState& DialogueRunner::start(Variables& variables) {
    m_variables = &variables;
    settle(m_def != nullptr ? m_def->start() : kDialogueEnd);
    return m_state;
}

const DialogueState& DialogueRunner::advance() {
    if (m_state.kind == DialogueState::Kind::Line) {
        settle(m_def->nodes()[m_state.node].next);
    }
    return m_state;
}

bool DialogueRunner::choose(usize visible) {
    if (m_state.kind != DialogueState::Kind::Choices || visible >= m_state.choices.size()) {
        return false;
    }
    const DialogueNode& node = m_def->nodes()[m_state.node];
    settle(node.options[m_state.choices[visible].option].next);
    return true;
}

void DialogueRunner::settle(u32 node) {
    constexpr int kMaxSteps = 1000; // a conversation that loops through sets and branches only ends here
    m_state = {};
    for (int step = 0; step < kMaxSteps && node != kDialogueEnd; ++step) {
        const DialogueNode& current = m_def->nodes()[node];
        switch (current.type) {
            case DialogueNode::Type::Line:
                m_state = {};
                m_state.kind = DialogueState::Kind::Line;
                m_state.speaker = current.speaker;
                m_state.text = interpolate(current.text, *m_variables);
                m_state.node = node;
                return;
            case DialogueNode::Type::Choice: {
                DialogueState shown;
                shown.kind = DialogueState::Kind::Choices;
                shown.node = node;
                for (usize index = 0; index < current.options.size(); ++index) {
                    const DialogueOption& option = current.options[index];
                    if (!option.condition || option.condition->evaluate(*m_variables)) {
                        shown.choices.push_back({.text = interpolate(option.text, *m_variables),
                                                 .option = static_cast<u32>(index)});
                    }
                }
                if (shown.choices.empty()) {
                    TESERRA_LOG_WARN(LogCategory::Scene,
                                     "Dialogue node '{}' has no option that can be chosen: the "
                                     "conversation ends",
                                     current.id);
                    return;
                }
                m_state = std::move(shown);
                return;
            }
            case DialogueNode::Type::Set: {
                if (current.add) {
                    const f64 sum = m_variables->number(current.variable).value_or(0.0) +
                                    (std::holds_alternative<i32>(current.value)
                                         ? static_cast<f64>(std::get<i32>(current.value))
                                         : static_cast<f64>(std::get<f32>(current.value)));
                    const bool whole =
                        std::holds_alternative<i32>(current.value) &&
                        (!m_variables->has(current.variable) || m_variables->get<i32>(current.variable));
                    if (whole) {
                        m_variables->set(current.variable, static_cast<i32>(sum));
                    } else {
                        m_variables->set(current.variable, static_cast<f32>(sum));
                    }
                } else {
                    m_variables->setValue(current.variable, current.value);
                }
                node = current.next;
                break;
            }
            case DialogueNode::Type::Branch:
                node = current.condition.has_value() && current.condition.value().evaluate(*m_variables)
                           ? current.next
                           : current.otherwise;
                break;
            case DialogueNode::Type::End:
                return;
        }
    }
}

} // namespace teserra::scene
