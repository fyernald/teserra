#include <teserra/debug_ui/behavior_tree_window.hpp>

#include <teserra/debug_ui/entity_inspector.hpp>
#include <teserra/ecs/world.hpp>

#include <imgui.h>

#include <array>
#include <cstddef>
#include <format>
#include <type_traits>
#include <variant>

namespace teserra::debugui {

namespace {

using scene::BtNodeType;
using scene::BtStatus;

// Deeper than any tree a builder or a file makes (a file stops at 64), so a broken definition cannot recurse
// for ever.
constexpr int kMaxDrawDepth = 128;

const char* statusName(BtStatus status) {
    switch (status) {
        case BtStatus::Success:
            return "Success";
        case BtStatus::Failure:
            return "Failure";
        case BtStatus::Running:
            return "Running";
    }
    return "?";
}

ImVec4 statusColor(BtStatus status) {
    switch (status) {
        case BtStatus::Success:
            return {0.45F, 0.85F, 0.45F, 1.0F};
        case BtStatus::Failure:
            return {0.9F, 0.45F, 0.4F, 1.0F};
        case BtStatus::Running:
            return {0.95F, 0.8F, 0.3F, 1.0F};
    }
    return {1.0F, 1.0F, 1.0F, 1.0F};
}

} // namespace

void collectAgents(ecs::World& world, std::vector<AgentRow>& rows) {
    rows.clear();
    for (const auto& [entity, tree] : world.view<const scene::BehaviorTree>()) {
        AgentRow row{.entity = entity, .status = tree.lastStatus()};
        if (const auto& def = tree.definition(); def != nullptr) {
            for (const u32 node : tree.runningNodes()) {
                ++row.running;
                if (row.action.empty() && node < def->nodeCount() &&
                    def->nodes()[node].type == BtNodeType::Action) {
                    row.action = def->name(node);
                }
            }
        }
        rows.push_back(row);
    }
}

std::string describeNode(const scene::BehaviorTreeDef& def, u32 node) {
    if (node >= def.nodeCount()) {
        return {};
    }
    const scene::BtNode& data = def.nodes()[node];
    const std::string_view name = def.name(node);
    switch (data.type) {
        case BtNodeType::Sequence:
            return "Sequence";
        case BtNodeType::Selector:
            return "Selector";
        case BtNodeType::ReactiveSequence:
            return "Reactive sequence";
        case BtNodeType::ReactiveSelector:
            return "Reactive selector";
        case BtNodeType::Wait:
            return std::format("Wait {:g} s", static_cast<double>(data.value));
        case BtNodeType::Parallel:
            return data.policy == scene::BtParallelPolicy::AllSucceed ? "Parallel (all succeed)"
                                                                      : "Parallel (any succeeds)";
        case BtNodeType::Utility:
            return "Utility";
        case BtNodeType::Inverter:
            return "Inverter";
        case BtNodeType::Repeater:
            return data.value > 0.0F ? std::format("Repeater x{:g}", static_cast<double>(data.value))
                                     : std::string("Repeater (for ever)");
        case BtNodeType::Cooldown:
            return std::format("Cooldown {:g} s", static_cast<double>(data.value));
        case BtNodeType::Condition:
            return name.empty() ? std::string("Condition") : std::format("Condition: {}", name);
        case BtNodeType::Action:
            return name.empty() ? std::string("Action") : std::format("Action: {}", name);
    }
    return {};
}

std::string describeValue(const scene::Blackboard::Value& value) {
    return std::visit(
        [](const auto& held) -> std::string {
            using T = std::decay_t<decltype(held)>;
            if constexpr (std::is_same_v<T, bool>) {
                return held ? "true" : "false";
            } else if constexpr (std::is_same_v<T, Vec2>) {
                return std::format("({:g}, {:g})", static_cast<double>(held.x), static_cast<double>(held.y));
            } else if constexpr (std::is_same_v<T, f32>) {
                return std::format("{:g}", static_cast<double>(held));
            } else {
                return std::format("{}", held); // an i32 or an entity
            }
        },
        value);
}

void BehaviorTreeWindow::draw(scene::SceneManager& scenes, EntityInspector* inspector) {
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

void BehaviorTreeWindow::drawScene(scene::Scene& scene, bool active, EntityInspector* inspector) {
    collectAgents(scene.world(), m_rows);
    ImGui::PushID(&scene);
    const std::string_view name = scene.name();
    ImGui::SetNextItemOpen(active, ImGuiCond_Once);
    const bool open = ImGui::CollapsingHeader(
        std::format("{}{} ({} agents)###scene", name, active ? " (active)" : "", m_rows.size()).c_str());
    if (!open) {
        ImGui::PopID();
        return;
    }
    if (m_rows.empty()) {
        ImGui::TextDisabled("No BehaviorTree.");
        ImGui::PopID();
        return;
    }
    if (ImGui::BeginTable("agents", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Entity");
        ImGui::TableSetupColumn("Last tick");
        ImGui::TableSetupColumn("Running action");
        ImGui::TableSetupColumn("Running nodes");
        ImGui::TableHeadersRow();
        std::array<char, 32> label{};
        for (usize index = 0; index < m_rows.size(); ++index) {
            const AgentRow& row = m_rows[index];
            ImGui::PushID(static_cast<int>(index));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            const auto written = std::format_to_n(label.data(), static_cast<std::ptrdiff_t>(label.size() - 1),
                                                  "{}", row.entity);
            *written.out = '\0';
            const bool selected = inspector != nullptr && inspector->selectedScene() == &scene &&
                                  inspector->selectedEntity() == row.entity;
            if (ImGui::Selectable(label.data(), selected) && inspector != nullptr) {
                inspector->select(scene, row.entity);
            }
            ImGui::TableNextColumn();
            ImGui::TextColored(statusColor(row.status), "%s", statusName(row.status));
            ImGui::TableNextColumn();
            if (row.action.empty()) {
                ImGui::TextDisabled("-");
            } else {
                ImGui::TextUnformatted(row.action.data(), row.action.data() + row.action.size());
            }
            ImGui::TableNextColumn();
            ImGui::Text("%u", row.running);
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (inspector != nullptr && inspector->selectedScene() == &scene) {
        const scene::BehaviorTree* tree =
            scene.world().tryGet<scene::BehaviorTree>(inspector->selectedEntity());
        if (tree != nullptr) {
            drawAgent(*tree);
        }
    }
    ImGui::PopID();
}

void BehaviorTreeWindow::drawAgent(const scene::BehaviorTree& tree) {
    ImGui::Separator();
    ImGui::Text("Selected agent: %s", statusName(tree.lastStatus()));
    const auto& def = tree.definition();
    if (def == nullptr || def->nodeCount() == 0) {
        ImGui::TextDisabled("No tree.");
    } else {
        m_isRunning.assign(def->nodeCount(), false);
        for (const u32 node : tree.runningNodes()) {
            if (node < m_isRunning.size()) {
                m_isRunning[node] = true;
            }
        }
        m_nextId = 0;
        drawNode(*def, def->root(), 0);
    }
    const std::span<const scene::Blackboard::Entry> entries = tree.blackboard().entries();
    if (entries.empty()) {
        ImGui::TextDisabled("Blackboard is empty.");
        return;
    }
    if (ImGui::BeginTable("blackboard", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Key");
        ImGui::TableSetupColumn("Value");
        ImGui::TableHeadersRow();
        for (const scene::Blackboard::Entry& entry : entries) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Text("%u", entry.key);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(describeValue(entry.value).c_str());
        }
        ImGui::EndTable();
    }
}

void BehaviorTreeWindow::drawNode(const scene::BehaviorTreeDef& def, u32 node, int depth) {
    if (node >= def.nodeCount() || depth > kMaxDrawDepth) {
        return;
    }
    const scene::BtNode& data = def.nodes()[node];
    const bool running = node < m_isRunning.size() && m_isRunning[node];
    const std::string label = describeNode(def, node) + (running ? "  (running)" : "");
    ImGui::PushID(m_nextId++);
    if (running) {
        ImGui::PushStyleColor(ImGuiCol_Text, statusColor(BtStatus::Running));
    }
    const bool leaf = data.childCount == 0;
    const bool open = ImGui::TreeNodeEx(label.c_str(), ImGuiTreeNodeFlags_DefaultOpen |
                                                           (leaf ? ImGuiTreeNodeFlags_Leaf : 0));
    if (running) {
        ImGui::PopStyleColor();
    }
    if (open) {
        for (u32 child = 0; child < data.childCount; ++child) {
            drawNode(def, def.children()[data.firstChild + child], depth + 1);
        }
        ImGui::TreePop();
    }
    ImGui::PopID();
}

} // namespace teserra::debugui
