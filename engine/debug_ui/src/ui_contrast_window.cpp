#include <teserra/debug_ui/ui_contrast_window.hpp>

#include <teserra/debug_ui/entity_inspector.hpp>
#include <teserra/ecs/world.hpp>
#include <teserra/scene/text.hpp>

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <string>
#include <string_view>

namespace teserra::debugui {

namespace {

// The colors of the engine are linear; ImGui shows them as they are, so a swatch takes an sRGB value.
ImVec4 swatch(Color color) {
    const auto encode = [](f32 value) { return std::pow(std::clamp(value, 0.0F, 1.0F), 1.0F / 2.2F); };
    return {encode(color.r), encode(color.g), encode(color.b), 1.0F};
}

// The first line of a text, cut to a length that fits a table cell.
std::string shorten(std::string_view text) {
    constexpr usize kMax = 28;
    const usize end = text.find('\n');
    std::string line(text.substr(0, end));
    if (line.size() > kMax || end != std::string_view::npos) {
        line = line.substr(0, kMax) + "...";
    }
    return line;
}

} // namespace

void UiContrastWindow::draw(scene::SceneManager& scenes, EntityInspector* inspector) {
    if (inspector != nullptr) {
        inspector->validate(scenes);
    }
    scene::Scene* const active = scenes.active();
    if (active == nullptr) {
        ImGui::TextDisabled("No active scene.");
        return;
    }
    scene::collectContrastIssues(active->world(), m_issues, options);
    if (m_issues.empty()) {
        ImGui::TextDisabled(
            "Every UI text has enough contrast (%.1f : 1 for normal text, %.1f : 1 for large).",
            static_cast<double>(options.normal), static_cast<double>(options.large));
        return;
    }
    ImGui::Text("%zu UI texts are hard to read", m_issues.size());
    if (!ImGui::BeginTable("contrast", 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        return;
    }
    ImGui::TableSetupColumn("Entity");
    ImGui::TableSetupColumn("Text");
    ImGui::TableSetupColumn("Contrast");
    ImGui::TableSetupColumn("Needs");
    ImGui::TableSetupColumn("Size");
    ImGui::TableSetupColumn("Colors");
    ImGui::TableHeadersRow();
    std::array<char, 32> label{};
    for (usize index = 0; index < m_issues.size(); ++index) {
        const scene::ContrastIssue& issue = m_issues[index];
        ImGui::PushID(static_cast<int>(index));
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        const auto written =
            std::format_to_n(label.data(), static_cast<std::ptrdiff_t>(label.size() - 1), "{}", issue.entity);
        *written.out = '\0';
        const bool selected = inspector != nullptr && inspector->selectedScene() == active &&
                              inspector->selectedEntity() == issue.entity;
        if (ImGui::Selectable(label.data(), selected) && inspector != nullptr) {
            inspector->select(*active, issue.entity);
        }
        ImGui::TableNextColumn();
        const scene::Text* text = active->world().tryGet<scene::Text>(issue.entity);
        ImGui::TextUnformatted(text != nullptr ? shorten(text->text).c_str() : "");
        ImGui::TableNextColumn();
        ImGui::Text("%.2f : 1", static_cast<double>(issue.ratio));
        ImGui::TableNextColumn();
        ImGui::Text("%.1f : 1", static_cast<double>(issue.required));
        ImGui::TableNextColumn();
        ImGui::Text("%.0f", static_cast<double>(issue.size));
        ImGui::TableNextColumn();
        ImGui::ColorButton("text", swatch(issue.text), ImGuiColorEditFlags_NoTooltip, {18.0F, 18.0F});
        ImGui::SameLine();
        ImGui::ColorButton("background", swatch(issue.background), ImGuiColorEditFlags_NoTooltip,
                           {18.0F, 18.0F});
        ImGui::PopID();
    }
    ImGui::EndTable();
}

} // namespace teserra::debugui
