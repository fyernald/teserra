#include <teserra/debug_ui/dialogue_window.hpp>

#include <imgui.h>

#include <format>
#include <type_traits>
#include <variant>

namespace teserra::debugui {

std::string describeValue(const scene::Variables::Value& value) {
    return std::visit(
        [](const auto& held) -> std::string {
            using Held = std::decay_t<decltype(held)>;
            if constexpr (std::is_same_v<Held, bool>) {
                return held ? "true" : "false";
            } else if constexpr (std::is_same_v<Held, std::string>) {
                return std::format("\"{}\"", held);
            } else {
                return std::format("{}", held);
            }
        },
        value);
}

namespace {

std::string kindName(const scene::Variables::Value& value) {
    switch (value.index()) {
        case 0:
            return "flag";
        case 1:
            return "int";
        case 2:
            return "float";
        default:
            return "text";
    }
}

} // namespace

void listVariables(const scene::Variables& variables, std::vector<VariableRow>& rows) {
    rows.clear();
    // Variables keeps its names sorted.
    variables.forEach([&](const std::string& name, const scene::Variables::Value& value) {
        rows.push_back({.name = name, .kind = kindName(value), .value = describeValue(value)});
    });
}

std::vector<std::string> describeConversation(const scene::DialogueRunner* runner) {
    if (runner == nullptr) {
        return {"No conversation."};
    }
    const scene::DialogueState& state = runner->state();
    const std::vector<scene::DialogueNode>& nodes = runner->definition().nodes();
    const auto nodeName = [&](u32 index) -> std::string {
        if (index == scene::kDialogueEnd) {
            return "end";
        }
        return index < nodes.size() ? nodes[index].id : "?";
    };
    switch (state.kind) {
        case scene::DialogueState::Kind::Ended:
            return {"Not running (ended or not started)."};
        case scene::DialogueState::Kind::Line:
            return {std::format("Line at '{}'", nodeName(state.node)),
                    state.speaker.empty() ? state.text : std::format("{}: {}", state.speaker, state.text)};
        case scene::DialogueState::Kind::Choices: {
            std::vector<std::string> lines{std::format("Choice at '{}'", nodeName(state.node))};
            if (!state.speaker.empty() || !state.text.empty()) {
                lines.push_back(state.speaker.empty() ? state.text
                                                      : std::format("{}: {}", state.speaker, state.text));
            }
            usize number = 1;
            for (const scene::DialogueState::Choice& choice : state.choices) {
                const u32 next = state.node < nodes.size() && choice.option < nodes[state.node].options.size()
                                     ? nodes[state.node].options[choice.option].next
                                     : scene::kDialogueEnd;
                lines.push_back(std::format("{}. {} -> {}", number, choice.text, nodeName(next)));
                ++number;
            }
            return lines;
        }
    }
    return {};
}

void DialogueWindow::draw(const scene::DialogueRunner* runner, const scene::Variables& variables) {
    for (const std::string& line : describeConversation(runner)) {
        ImGui::TextUnformatted(line.c_str(), line.c_str() + line.size());
    }
    ImGui::Separator();
    listVariables(variables, m_rows);
    ImGui::Text("Variables (%zu)", m_rows.size());
    if (m_rows.empty()) {
        ImGui::TextDisabled("None set.");
        return;
    }
    if (!ImGui::BeginTable("variables", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        return;
    }
    ImGui::TableSetupColumn("Name");
    ImGui::TableSetupColumn("Kind");
    ImGui::TableSetupColumn("Value");
    ImGui::TableHeadersRow();
    for (const VariableRow& row : m_rows) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(row.name.c_str(), row.name.c_str() + row.name.size());
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(row.kind.c_str(), row.kind.c_str() + row.kind.size());
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(row.value.c_str(), row.value.c_str() + row.value.size());
    }
    ImGui::EndTable();
}

} // namespace teserra::debugui
