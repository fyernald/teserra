#include <teserra/debug_ui/input_window.hpp>

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <string_view>
#include <variant>

namespace teserra::debugui {

namespace {

using platform::Axis2DKeys;
using platform::AxisSource;

[[nodiscard]] std::string_view kindName(platform::ActionKind kind) noexcept {
    switch (kind) {
        case platform::ActionKind::Button:
            return "button";
        case platform::ActionKind::Axis:
            return "axis";
        case platform::ActionKind::Axis2D:
            return "2D axis";
    }
    return "button";
}

void append(std::string& text, std::string_view part, std::string_view separator = ", ") {
    if (!text.empty()) {
        text += separator;
    }
    text += part;
}

[[nodiscard]] std::string describeAxis(const AxisSource& axis) {
    return platform::describe(axis.negative) + " / " + platform::describe(axis.positive);
}

[[nodiscard]] std::string describeDirection(const platform::Axis2DSource& direction) {
    if (const auto* keys = std::get_if<Axis2DKeys>(&direction)) {
        return platform::describe(keys->left) + " " + platform::describe(keys->right) + " " +
               platform::describe(keys->down) + " " + platform::describe(keys->up);
    }
    return std::get<platform::GamepadStick>(direction) == platform::GamepadStick::Left ? "left stick"
                                                                                       : "right stick";
}

} // namespace

std::string describeSources(const platform::ActionDefinition& definition) {
    std::string text;
    for (const platform::ActionSource& source : definition.buttons) {
        append(text, platform::describe(source));
    }
    for (const AxisSource& axis : definition.axes) {
        append(text, describeAxis(axis));
    }
    for (const platform::Axis2DSource& direction : definition.directions) {
        append(text, describeDirection(direction));
    }
    return text.empty() ? "none" : text;
}

void listActions(const platform::InputActions& actions, std::vector<ActionRow>& rows) {
    rows.resize(actions.size());
    for (usize index = 0; index < rows.size(); ++index) {
        const platform::ActionId id{.index = static_cast<u32>(index)};
        const platform::ActionDefinition& definition = actions.definition(id);
        const platform::ActionState& state = actions.state(id);
        ActionRow& row = rows[index];
        row.name.assign(definition.name); // keeps the string's memory from frame to frame
        row.kind.assign(kindName(definition.kind));
        row.sources = describeSources(definition);
        row.rebound = !actions.isDefault(id);
        row.down = state.down;
        row.value = state.value;
        row.vector = state.vector;
    }
}

void InputWindow::draw(const platform::InputActions& actions) {
    const std::optional<u32> gamepad = actions.gamepad();
    ImGui::Text("Last used: %s",
                actions.lastDevice() == platform::InputDevice::Gamepad ? "gamepad" : "keyboard and mouse");
    if (gamepad) {
        ImGui::Text("Gamepad actions read gamepad %u", *gamepad);
    } else {
        ImGui::TextDisabled("Gamepad actions read no gamepad");
    }
    listActions(actions, m_rows);
    if (m_rows.empty()) {
        ImGui::TextDisabled("This game defines no input actions");
        return;
    }

    constexpr ImGuiTableFlags kFlags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV |
                                       ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY;
    if (!ImGui::BeginTable("##actions", 4, kFlags)) {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Action");
    ImGui::TableSetupColumn("Kind");
    ImGui::TableSetupColumn("Sources", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Value");
    ImGui::TableHeadersRow();
    for (const ActionRow& row : m_rows) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(row.name.c_str());
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(row.kind.c_str());
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(row.sources.c_str());
        if (row.rebound) {
            ImGui::SameLine();
            ImGui::TextColored({1.0F, 0.85F, 0.3F, 1.0F}, "(rebound)");
        }
        ImGui::TableNextColumn();
        if (row.kind == "2D axis") {
            ImGui::Text("%+.2f, %+.2f", static_cast<double>(row.vector.x), static_cast<double>(row.vector.y));
        } else {
            // A button's value is 0 to 1 and an axis's -1 to 1: the bar shows the strength either way.
            ImGui::ProgressBar(std::clamp(std::abs(row.value), 0.0F, 1.0F), {80.0F, 0.0F},
                               row.down ? "down" : "");
            ImGui::SameLine();
            ImGui::Text("%+.2f", static_cast<double>(row.value));
        }
    }
    ImGui::EndTable();
}

} // namespace teserra::debugui
