#include <teserra/editor/panels/outliner.hpp>

#include <teserra/editor/actions.hpp>
#include <teserra/editor/document.hpp>
#include <teserra/editor/edits.hpp>
#include <teserra/editor/theme.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/name.hpp>
#include <teserra/scene/prefab.hpp>
#include <teserra/scene/scene_file.hpp>

#include "widgets.hpp"
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <format>
#include <utility>

namespace teserra::editor {

namespace {

// The kinds an entity is shown as, by the component that makes it one, first match wins.
struct KindOf {
    std::string_view component;
    std::string_view kind;
};
constexpr std::array kKinds{
    KindOf{"Camera", "Camera"},         KindOf{"Tilemap", "Tilemap"},
    KindOf{"SpriteRenderer", "Sprite"}, KindOf{"Text", "Text"},
    KindOf{"PointLight2D", "Light"},    KindOf{"SpotLight2D", "Light"},
    KindOf{"AudioSource", "Sound"},     KindOf{"ParticleEmitter", "Particles"},
    KindOf{"UiRect", "Game UI"},        KindOf{"RigidBody2D", "Body"},
    KindOf{"Collider2D", "Collider"},
};

// The components every entity may have, which say nothing about its kind.
constexpr std::array<std::string_view, 4> kCommon{"Name", "Transform", "Parent", "StableId"};

bool containsNoCase(std::string_view text, std::string_view part) {
    if (part.empty()) {
        return true;
    }
    const auto lower = [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); };
    return std::ranges::search(text, part, {}, lower, lower).begin() != text.end();
}

std::string nameOf(Document& document, ecs::Entity entity, u64 id) {
    const scene::Name* name = document.world().tryGet<scene::Name>(entity);
    return name != nullptr && !name->value.empty() ? name->value : std::format("Entity {:x}", id);
}

// The children of `entity` that have a stable id, in the order they were attached.
std::vector<ecs::Entity> childrenOf(Document& document, ecs::Entity entity) {
    std::vector<ecs::Entity> children;
    if (const scene::Children* list = document.world().tryGet<scene::Children>(entity)) {
        for (const ecs::Entity child : list->entities) {
            if (document.idOf(child) != 0) {
                children.push_back(child);
            }
        }
    }
    return children;
}

// Adds the rows of `entity` and below it, as outlinerRows() lists them; whether any of them matches.
bool addRows(Document& document, ecs::Entity entity, u32 depth, std::string_view search,
             const std::unordered_set<u64>& collapsed, std::vector<OutlinerRow>& rows) {
    const u64 id = document.idOf(entity);
    OutlinerRow row{.entity = entity,
                    .id = id,
                    .name = nameOf(document, entity, id),
                    .kind = entityKind(document, entity),
                    .depth = depth};
    const std::vector<ecs::Entity> children = childrenOf(document, entity);
    row.hasChildren = !children.empty();
    const bool matches = containsNoCase(row.name, search) || containsNoCase(row.kind, search);
    const usize at = rows.size();
    rows.push_back(std::move(row));
    // While searching, a parent opens to show what matches below it.
    bool below = false;
    if (!search.empty() || !collapsed.contains(id)) {
        for (const ecs::Entity child : children) {
            below = addRows(document, child, depth + 1, search, collapsed, rows) || below;
        }
    }
    if (!search.empty() && !matches) {
        if (!below) {
            rows.resize(at); // neither it nor anything below it matches
            return false;
        }
        rows[at].context = true;
    }
    return matches || below;
}

} // namespace

std::string entityKind(Document& document, ecs::Entity entity) {
    ecs::World& world = document.world();
    const scene::SceneSchema& schema = document.schema();
    if (world.has<scene::PrefabInstance>(entity)) {
        return "Prefab";
    }
    for (const KindOf& kind : kKinds) {
        const scene::SceneSchema::Entry* entry = schema.find(kind.component);
        if (entry != nullptr && entry->has(world, entity)) {
            return std::string(kind.kind);
        }
    }
    for (const scene::SceneSchema::Entry& entry : schema.entries()) {
        if (std::ranges::find(kCommon, entry.name) == kCommon.end() && entry.has(world, entity)) {
            return std::string(entry.name);
        }
    }
    return "Entity";
}

std::vector<OutlinerRow> outlinerRows(Document& document, std::string_view search,
                                      const std::unordered_set<u64>& collapsed) {
    ecs::World& world = document.world();
    std::vector<std::pair<u64, ecs::Entity>> roots;
    world.forEachEntity([&](ecs::Entity entity) {
        const scene::StableId* id = world.tryGet<scene::StableId>(entity);
        const scene::Parent* parent = world.tryGet<scene::Parent>(entity);
        if (id != nullptr && id->value != 0 && !world.has<scene::PrefabPart>(entity) &&
            (parent == nullptr || !world.isAlive(parent->entity))) {
            roots.emplace_back(id->value, entity);
        }
    });
    std::ranges::sort(roots, {}, &std::pair<u64, ecs::Entity>::first);
    std::vector<OutlinerRow> rows;
    for (const auto& [id, entity] : roots) {
        addRows(document, entity, 0, search, collapsed, rows);
    }
    return rows;
}

void OutlinerPanel::draw(EditorContext& context) {
    Document& document = context.document;
    const ThemeColors& colors = context.theme.colors;
    ImGui::SetNextItemWidth(-ImGui::CalcTextSize("Add").x - ImGui::GetStyle().FramePadding.x * 2.0F -
                            ImGui::GetStyle().ItemSpacing.x);
    detail::inputText("##search", m_search, "Search by name or type");
    ImGui::SameLine();
    if (ImGui::Button("Add")) {
        static_cast<void>(context.actions.run("create.entity"));
    }

    const std::vector<OutlinerRow> rows = outlinerRows(document, m_search, m_collapsed);
    constexpr ImGuiTableFlags kTable =
        ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV;
    if (!ImGui::BeginTable("##outliner", 2, kTable)) {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("Tile layer   ").x);
    ImGui::TableHeadersRow();
    u64 reparentId = 0;
    u64 newParentId = 0;
    for (const OutlinerRow& row : rows) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::PushID(static_cast<int>(row.id ^ (row.id >> 32U)));
        ImGui::Indent(static_cast<f32>(row.depth) * ImGui::GetStyle().IndentSpacing);
        if (row.hasChildren) {
            const bool open = !m_collapsed.contains(row.id) || !m_search.empty();
            if (ImGui::ArrowButton("##open", open ? ImGuiDir_Down : ImGuiDir_Right) && m_search.empty()) {
                if (open) {
                    m_collapsed.insert(row.id);
                } else {
                    m_collapsed.erase(row.id);
                }
            }
            ImGui::SameLine();
        } else {
            ImGui::Dummy({ImGui::GetFrameHeight(), ImGui::GetFrameHeight()});
            ImGui::SameLine();
        }
        if (m_renaming == row.id) {
            if (ImGui::IsWindowAppearing() || !ImGui::IsAnyItemActive()) {
                ImGui::SetKeyboardFocusHere();
            }
            ImGui::SetNextItemWidth(-1.0F);
            if (detail::inputText("##rename", m_rename, nullptr, ImGuiInputTextFlags_EnterReturnsTrue)) {
                static_cast<void>(rename(document, row.entity, m_rename));
                m_renaming = 0;
            } else if (ImGui::IsItemDeactivated()) {
                m_renaming = 0; // Escape or a click elsewhere: the name stays
            }
        } else {
            if (row.context) {
                ImGui::PushStyleColor(ImGuiCol_Text, detail::toImGui(colors.textMuted));
            }
            const bool selected = document.isSelected(row.id);
            if (ImGui::Selectable(row.name.c_str(), selected,
                                  ImGuiSelectableFlags_SpanAllColumns |
                                      ImGuiSelectableFlags_AllowDoubleClick)) {
                if (ImGui::GetIO().KeyCtrl) {
                    std::vector<u64> ids(document.selection().begin(), document.selection().end());
                    if (selected) {
                        std::erase(ids, row.id);
                    } else {
                        ids.push_back(row.id);
                    }
                    document.select(std::span<const u64>(ids));
                } else {
                    const std::array one{row.id};
                    document.select(std::span<const u64>(one));
                }
                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    m_renaming = row.id;
                    m_rename = row.name;
                }
            }
            if (row.context) {
                ImGui::PopStyleColor();
            }
            // A row dragged onto another becomes its child.
            if (ImGui::BeginDragDropSource()) {
                ImGui::SetDragDropPayload("teserra.entity", &row.id, sizeof(row.id));
                ImGui::TextUnformatted(row.name.c_str());
                ImGui::EndDragDropSource();
            }
            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("teserra.entity")) {
                    std::copy_n(static_cast<const std::byte*>(payload->Data), sizeof(reparentId),
                                reinterpret_cast<std::byte*>(&reparentId));
                    newParentId = row.id;
                }
                ImGui::EndDragDropTarget();
            }
        }
        ImGui::Unindent(static_cast<f32>(row.depth) * ImGui::GetStyle().IndentSpacing);
        ImGui::TableNextColumn();
        ImGui::TextDisabled("%s", row.kind.c_str());
        ImGui::PopID();
    }
    ImGui::EndTable();
    // A row dropped below the rows goes to the top of the scene.
    if (ImGui::BeginDragDropTargetCustom(ImGui::GetCurrentWindow()->InnerRect,
                                         ImGui::GetID("##outliner.top"))) {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("teserra.entity")) {
            std::copy_n(static_cast<const std::byte*>(payload->Data), sizeof(reparentId),
                        reinterpret_cast<std::byte*>(&reparentId));
            newParentId = 0;
        }
        ImGui::EndDragDropTarget();
    }
    if (reparentId != 0 && reparentId != newParentId) {
        const std::array children{document.entity(reparentId)};
        static_cast<void>(setParent(document, children, document.entity(newParentId)));
    }
}

} // namespace teserra::editor
