#include <teserra/debug_ui/services_window.hpp>

#include <imgui.h>

#include <format>
#include <memory>
#include <optional>
#include <span>
#include <variant>

namespace teserra::debugui {

namespace {

void addRow(const platform::Services& service, std::vector<ServiceRow>& rows) {
    ServiceRow& row = rows.emplace_back();
    row.name.assign(service.name());
    row.connected = service.status() == platform::ServiceStatus::Connected;
    if (const std::optional<platform::ServiceUser> user = service.user()) {
        row.user = std::format("{} ({})", user->name, user->id);
    }
    row.overlayActive = service.isOverlayActive();
}

[[nodiscard]] std::string statText(const std::optional<platform::StatValue>& value) {
    if (!value) {
        return "?";
    }
    if (const i32* whole = std::get_if<i32>(&*value)) {
        return std::to_string(*whole);
    }
    return std::format("{:.2f}", std::get<f32>(*value));
}

} // namespace

void listServices(const platform::ServiceSet& services, std::vector<ServiceRow>& rows) {
    rows.clear();
    for (const std::unique_ptr<platform::Services>& service : services.services()) {
        addRow(*service, rows);
    }
}

void listAchievements(const assets::AchievementsFile& file, const platform::Services& services,
                      std::vector<AchievementRow>& rows) {
    const std::span<const assets::AchievementDefinition> achievements = file.achievements();
    rows.resize(achievements.size());
    for (usize index = 0; index < rows.size(); ++index) {
        const assets::AchievementDefinition& definition = achievements[index];
        AchievementRow& row = rows[index];
        row.id.assign(definition.id);
        row.name.assign(definition.name);
        row.description.assign(definition.description);
        row.hidden = definition.hidden;
        row.unlocked = services.isAchievementUnlocked(definition.id);
        row.rule = definition.unlock
                       ? std::format("{} >= {}", definition.unlock->stat, definition.unlock->atLeast)
                       : std::string{};
    }
}

void listStats(const assets::AchievementsFile& file, const platform::Services& services,
               std::vector<StatRow>& rows) {
    const std::span<const assets::StatDefinition> stats = file.stats();
    rows.resize(stats.size());
    for (usize index = 0; index < rows.size(); ++index) {
        rows[index].id.assign(stats[index].id);
        rows[index].name.assign(stats[index].name);
        rows[index].value = statText(services.stat(stats[index].id));
    }
}

void ServicesWindow::draw(platform::ServiceSet& services, const assets::AchievementsFile& file) {
    constexpr ImGuiTableFlags kFlags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV;
    listServices(services, m_services);
    if (m_services.empty()) {
        ImGui::TextDisabled("No service: every call does nothing (no Steam library next to the executable)");
    } else if (ImGui::BeginTable("##services", 4, kFlags)) {
        ImGui::TableSetupColumn("Service");
        ImGui::TableSetupColumn("Status");
        ImGui::TableSetupColumn("Player", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Overlay");
        ImGui::TableHeadersRow();
        for (const ServiceRow& row : m_services) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(row.name.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(row.connected ? "connected" : "offline");
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(row.user.empty() ? "-" : row.user.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(row.overlayActive ? "open" : "-");
        }
        ImGui::EndTable();
    }

    if (file.achievements().empty() && file.stats().empty()) {
        ImGui::TextDisabled("No achievements file (ServicesSettings::achievementsFile)");
        return;
    }
    listAchievements(file, services, m_achievements);
    bool changed = false;
    if (!m_achievements.empty() && ImGui::BeginTable("##achievements", 4, kFlags)) {
        ImGui::TableSetupColumn("Achievement", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Unlocks by");
        ImGui::TableSetupColumn("State");
        ImGui::TableSetupColumn("##button");
        ImGui::TableHeadersRow();
        for (const AchievementRow& row : m_achievements) {
            ImGui::PushID(row.id.c_str());
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Text("%s%s", row.name.c_str(), row.hidden ? " (hidden)" : "");
            if (ImGui::IsItemHovered() && !row.description.empty()) {
                ImGui::SetTooltip("%s: %s", row.id.c_str(), row.description.c_str());
            }
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(row.rule.empty() ? "a call" : row.rule.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(!row.unlocked ? "unknown" : *row.unlocked ? "unlocked" : "locked");
            ImGui::TableNextColumn();
            if (row.unlocked == false && ImGui::SmallButton("Unlock")) {
                services.unlockAchievement(row.id);
                changed = true;
            } else if (row.unlocked == true && ImGui::SmallButton("Lock")) {
                services.clearAchievement(row.id);
                changed = true;
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (changed) {
        services.storeStats();
    }

    listStats(file, services, m_stats);
    if (!m_stats.empty() && ImGui::BeginTable("##stats", 2, kFlags)) {
        ImGui::TableSetupColumn("Stat", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Value");
        ImGui::TableHeadersRow();
        for (const StatRow& row : m_stats) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(row.name.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(row.value.c_str());
        }
        ImGui::EndTable();
    }
}

} // namespace teserra::debugui
