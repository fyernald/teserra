#include <teserra/debug_ui/state_machine_window.hpp>

#include <teserra/debug_ui/entity_inspector.hpp>
#include <teserra/ecs/world.hpp>
#include <teserra/scene/animator.hpp>
#include <teserra/scene/property_animation.hpp>
#include <teserra/scene/state_machine.hpp>

#include <imgui.h>

#include <array>
#include <cstddef>
#include <format>

namespace teserra::debugui {

void collectMachines(ecs::World& world, std::vector<MachineRow>& rows) {
    rows.clear();
    for (auto [entity, machine] : world.view<const scene::StateMachine>()) {
        rows.push_back({.entity = entity,
                        .kind = MachineKind::StateMachine,
                        .state = machine.stateName(),
                        .seconds = machine.timeInState(),
                        .pending = machine.hasRequest()});
    }
    for (auto [entity, animator] : world.view<const scene::Animator>()) {
        const scene::AnimationPlayer* player = world.tryGet<scene::AnimationPlayer>(entity);
        rows.push_back({.entity = entity,
                        .kind = MachineKind::Animator,
                        .state = animator.stateName(),
                        .seconds = player != nullptr ? player->time : 0.0F,
                        .pending = player != nullptr && player->blendFrom != nullptr});
    }
}

void StateMachineWindow::draw(scene::SceneManager& scenes, EntityInspector* inspector) {
    if (inspector != nullptr) {
        inspector->validate(scenes);
    }
    scene::Scene* const active = scenes.active();
    if (active != nullptr) {
        drawScene(*active, true, inspector);
    }
    scenes.forEach([&](scene::Scene& scene) {
        if (&scene != active) {
            drawScene(scene, false, inspector);
        }
    });
}

void StateMachineWindow::drawScene(scene::Scene& scene, bool active, EntityInspector* inspector) {
    collectMachines(scene.world(), m_rows);
    ImGui::PushID(&scene);
    const std::string_view name = scene.name();
    ImGui::SetNextItemOpen(active, ImGuiCond_Once);
    const bool open = ImGui::CollapsingHeader(
        std::format("{}{} ({} machines)###scene", name, active ? " (active)" : "", m_rows.size()).c_str());
    if (!open || m_rows.empty() ||
        !ImGui::BeginTable("machines", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        if (open && m_rows.empty()) {
            ImGui::TextDisabled("No StateMachine or Animator.");
        }
        ImGui::PopID();
        return;
    }
    ImGui::TableSetupColumn("Entity");
    ImGui::TableSetupColumn("Kind");
    ImGui::TableSetupColumn("State");
    ImGui::TableSetupColumn("Time");
    ImGui::TableHeadersRow();
    std::array<char, 32> label{};
    for (usize index = 0; index < m_rows.size(); ++index) {
        const MachineRow& row = m_rows[index];
        ImGui::PushID(static_cast<int>(index));
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        const auto written =
            std::format_to_n(label.data(), static_cast<std::ptrdiff_t>(label.size() - 1), "{}", row.entity);
        *written.out = '\0';
        const bool selected = inspector != nullptr && inspector->selectedScene() == &scene &&
                              inspector->selectedEntity() == row.entity;
        if (ImGui::Selectable(label.data(), selected) && inspector != nullptr) {
            inspector->select(scene, row.entity);
        }
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(row.kind == MachineKind::StateMachine ? "StateMachine" : "Animator");
        ImGui::TableNextColumn();
        if (row.state.empty()) {
            ImGui::TextDisabled("(not started)");
        } else {
            ImGui::TextUnformatted(row.state.data(), row.state.data() + row.state.size());
        }
        if (row.pending && !row.state.empty()) {
            ImGui::SameLine();
            ImGui::TextDisabled(row.kind == MachineKind::StateMachine ? "(change waiting)" : "(blending)");
        }
        ImGui::TableNextColumn();
        ImGui::Text("%.2f s", static_cast<double>(row.seconds));
        ImGui::PopID();
    }
    ImGui::EndTable();
    ImGui::PopID();
}

} // namespace teserra::debugui
