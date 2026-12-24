#include <teserra/debug_ui/physics_window.hpp>

#include <teserra/scene/physics.hpp>
#include <teserra/scene/physics_debug.hpp>

#include <imgui.h>

#include <algorithm>
#include <format>
#include <string_view>

namespace teserra::debugui {

void PhysicsWindow::draw(scene::SceneManager& scenes) {
    scene::Scene* const active = scenes.active();
    if (active != nullptr) {
        drawScene(*active, true);
    }
    scenes.forEach([&](scene::Scene& scene) {
        if (&scene != active) {
            drawScene(scene, false);
        }
    });
}

void PhysicsWindow::drawScene(scene::Scene& scene, bool active) {
    ImGui::PushID(&scene);
    const std::string_view name = scene.name();
    ImGui::SetNextItemOpen(active, ImGuiCond_Once);
    if (!ImGui::CollapsingHeader(std::format("{}{}###scene", name, active ? " (active)" : "").c_str())) {
        ImGui::PopID();
        return;
    }

    if (const auto* world = scene.world().resource<scene::PhysicsWorld2D>().world(); world != nullptr) {
        const auto stats = world->stats();
        ImGui::Text("Bodies: %u, %u awake", stats.bodies, stats.awakeBodies);
        ImGui::Text("Shapes: %u", stats.shapes);
        ImGui::Text("Contacts: %u", stats.contacts);
        ImGui::Text("Joints: %u", stats.joints);
        ImGui::Text("Last step: %.2f ms", static_cast<double>(stats.stepMilliseconds));
        if (active) {
            m_milliseconds[m_next] = stats.stepMilliseconds;
            m_next = (m_next + 1) % kHistory;
            const f32 most = *std::ranges::max_element(m_milliseconds);
            ImGui::PlotLines("##steps", m_milliseconds.data(), static_cast<int>(kHistory),
                             static_cast<int>(m_next), std::format("up to {:.2f} ms", most).c_str(), 0.0F,
                             std::max(most, 1.0F), ImVec2(-1.0F, ImGui::GetFontSize() * 4.0F));
        }
    } else {
        ImGui::TextDisabled("No bodies.");
    }

    auto& debug = scene.world().resource<scene::PhysicsDebug>();
    ImGui::Checkbox("Draw", &debug.enabled);
    ImGui::BeginDisabled(!debug.enabled);
    ImGui::Checkbox("Shapes", &debug.shapes);
    ImGui::SameLine();
    ImGui::Checkbox("Contacts", &debug.contacts);
    ImGui::SameLine();
    ImGui::Checkbox("Joints", &debug.joints);
    ImGui::SameLine();
    ImGui::Checkbox("Centers of mass", &debug.massCenters);
    ImGui::EndDisabled();
    ImGui::PopID();
}

} // namespace teserra::debugui
