#include <teserra/editor/panels/inspector.hpp>

#include <teserra/core/assert.hpp>
#include <teserra/editor/document.hpp>
#include <teserra/editor/edits.hpp>
#include <teserra/editor/theme.hpp>
#include <teserra/scene/name.hpp>
#include <teserra/scene/scene_file.hpp>

#include "widgets.hpp"
#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <format>
#include <functional>
#include <numbers>

namespace teserra::editor {

namespace {

// The bytes a field of `field`'s type takes; 0 for a string.
usize fieldSize(const ecs::FieldDescriptor& field) noexcept {
    switch (field.type) {
        case ecs::FieldType::Bool:
        case ecs::FieldType::U8:
            return 1;
        case ecs::FieldType::I16:
            return 2;
        case ecs::FieldType::I32:
        case ecs::FieldType::U32:
        case ecs::FieldType::F32:
            return 4;
        case ecs::FieldType::Vec2:
        case ecs::FieldType::Entity:
            return 8;
        case ecs::FieldType::Vec3:
            return 12;
        case ecs::FieldType::Vec4:
        case ecs::FieldType::Quat:
        case ecs::FieldType::Color:
        case ecs::FieldType::Rect:
            return 16;
        case ecs::FieldType::Enum:
            return field.enumSize;
        case ecs::FieldType::String:
            return 0;
    }
    return 0;
}

template <typename T>
T& as(FieldValue& value) noexcept {
    static_assert(sizeof(T) <= sizeof(FieldValue::bytes) && alignof(T) <= alignof(FieldValue));
    return *std::launder(reinterpret_cast<T*>(value.bytes.data()));
}

// The value of an enumeration field, widened to i64 as its size and sign say.
i64 enumValue(const ecs::FieldDescriptor& field, const FieldValue& value) noexcept {
    const std::byte* bytes = value.bytes.data();
    switch (field.enumSize) {
        case 1: {
            u8 raw = 0;
            std::memcpy(&raw, bytes, 1);
            return field.enumSigned ? static_cast<i64>(static_cast<i8>(raw)) : static_cast<i64>(raw);
        }
        case 2: {
            u16 raw = 0;
            std::memcpy(&raw, bytes, 2);
            return field.enumSigned ? static_cast<i64>(static_cast<i16>(raw)) : static_cast<i64>(raw);
        }
        case 4: {
            u32 raw = 0;
            std::memcpy(&raw, bytes, 4);
            return field.enumSigned ? static_cast<i64>(static_cast<i32>(raw)) : static_cast<i64>(raw);
        }
        default: {
            i64 raw = 0;
            std::memcpy(&raw, bytes, 8);
            return raw;
        }
    }
}

void setEnumValue(const ecs::FieldDescriptor& field, FieldValue& value, i64 number) noexcept {
    // The low bytes of the number are the enum's on the little-endian machines the engine runs on.
    std::memcpy(value.bytes.data(), &number, field.enumSize);
}

// One box of a vector, with the axis's color on its left edge.
bool axisBox(const char* id, f32& component, Color axis, f32 width, f32 speed) {
    ImGui::SetNextItemWidth(width);
    const ImVec2 start = ImGui::GetCursorScreenPos();
    const bool changed = ImGui::DragFloat(id, &component, speed, 0.0F, 0.0F, "%.3g");
    const f32 bar = std::max(2.0F, ImGui::GetStyle().FrameRounding);
    ImGui::GetWindowDrawList()->AddRectFilled(start, {start.x + bar, start.y + ImGui::GetFrameHeight()},
                                              detail::packed(axis), ImGui::GetStyle().FrameRounding,
                                              ImDrawFlags_RoundCornersLeft);
    return changed;
}

bool vectorWidget(f32* components, int count, const Theme& theme, f32 speed = 0.05F) {
    const std::array<Color, 4> axes{theme.colors.axisX, theme.colors.axisY, theme.colors.axisZ,
                                    theme.colors.textMuted};
    const f32 spacing = ImGui::GetStyle().ItemInnerSpacing.x;
    const f32 width =
        (ImGui::GetContentRegionAvail().x - spacing * static_cast<f32>(count - 1)) / static_cast<f32>(count);
    bool changed = false;
    for (int axis = 0; axis < count; ++axis) {
        if (axis > 0) {
            ImGui::SameLine(0.0F, spacing);
        }
        changed = axisBox(std::format("##{}", axis).c_str(), components[axis], axes[static_cast<usize>(axis)],
                          width, speed) ||
                  changed;
    }
    return changed;
}

// The label column of a row of the inspector, then the cursor at the value column.
void label(std::string_view text, const Theme& theme) {
    const f32 width = ImGui::GetContentRegionAvail().x * theme.metrics.labelWidth;
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%.*s", static_cast<int>(text.size()), text.data());
    ImGui::SameLine(width);
    ImGui::SetNextItemWidth(-1.0F);
}

// A name for the gesture of editing one field of one entity, so its drag is one step of the history.
u64 gestureKey(u64 entity, std::string_view component, std::string_view field) noexcept {
    const usize hash = std::hash<std::string_view>{}(component) * 31U + std::hash<std::string_view>{}(field);
    return (entity * 0x9E3779B97F4A7C15ULL) ^ static_cast<u64>(hash) ^ 1U;
}

} // namespace

void FieldValue::read(const ecs::FieldDescriptor& field, const void* component) {
    const auto* source = static_cast<const std::byte*>(component) + field.offset;
    if (field.type == ecs::FieldType::String) {
        text = *std::launder(reinterpret_cast<const std::string*>(source));
        return;
    }
    std::memcpy(bytes.data(), source, fieldSize(field));
}

void FieldValue::write(const ecs::FieldDescriptor& field, void* component) const {
    auto* target = static_cast<std::byte*>(component) + field.offset;
    if (field.type == ecs::FieldType::String) {
        *std::launder(reinterpret_cast<std::string*>(target)) = text;
        return;
    }
    std::memcpy(target, bytes.data(), fieldSize(field));
}

bool fieldWidget(const ecs::FieldDescriptor& field, std::string_view name, FieldValue& value,
                 const Theme& theme) {
    ImGui::PushID(name.data(), name.data() + name.size());
    label(name, theme);
    bool changed = false;
    switch (field.type) {
        case ecs::FieldType::Bool:
            changed = ImGui::Checkbox("##value", &as<bool>(value));
            break;
        case ecs::FieldType::I32:
            changed = ImGui::DragScalar("##value", ImGuiDataType_S32, &as<i32>(value), 0.2F);
            break;
        case ecs::FieldType::U32:
            changed = ImGui::DragScalar("##value", ImGuiDataType_U32, &as<u32>(value), 0.2F);
            break;
        case ecs::FieldType::I16:
            changed = ImGui::DragScalar("##value", ImGuiDataType_S16, &as<i16>(value), 0.2F);
            break;
        case ecs::FieldType::U8:
            changed = ImGui::DragScalar("##value", ImGuiDataType_U8, &as<u8>(value), 0.2F);
            break;
        case ecs::FieldType::F32:
            changed = ImGui::DragFloat("##value", &as<f32>(value), 0.01F, 0.0F, 0.0F, "%.3g");
            break;
        case ecs::FieldType::Vec2:
            changed = vectorWidget(&as<Vec2>(value).x, 2, theme);
            break;
        case ecs::FieldType::Vec3:
            changed = vectorWidget(&as<Vec3>(value).x, 3, theme);
            break;
        case ecs::FieldType::Vec4:
            changed = vectorWidget(&as<Vec4>(value).x, 4, theme);
            break;
        case ecs::FieldType::Rect: {
            Rect& rect = as<Rect>(value);
            std::array<f32, 4> parts{rect.position.x, rect.position.y, rect.size.x, rect.size.y};
            if (vectorWidget(parts.data(), 4, theme)) {
                rect = Rect{.position = {parts[0], parts[1]}, .size = {parts[2], parts[3]}};
                changed = true;
            }
            break;
        }
        case ecs::FieldType::Quat: {
            // In degrees, as people think of rotations; the quaternion is built again from them.
            Quat& rotation = as<Quat>(value);
            constexpr f32 kDegrees = 180.0F / std::numbers::pi_v<f32>;
            Vec3 angles = math::eulerAngles(rotation) * kDegrees;
            if (vectorWidget(&angles.x, 3, theme, 0.5F)) {
                rotation = math::normalize(Quat(angles / kDegrees));
                changed = true;
            }
            break;
        }
        case ecs::FieldType::Color:
            changed = ImGui::ColorEdit4("##value", &as<Color>(value).r, ImGuiColorEditFlags_Float);
            break;
        case ecs::FieldType::String:
            changed = detail::inputText("##value", value.text);
            break;
        case ecs::FieldType::Enum: {
            const i64 current = enumValue(field, value);
            const auto found = std::ranges::find(field.enumValues, current, &ecs::EnumValue::value);
            const std::string preview =
                found != field.enumValues.end() ? std::string(found->name) : std::format("{}", current);
            if (ImGui::BeginCombo("##value", preview.c_str())) {
                for (const ecs::EnumValue& option : field.enumValues) {
                    if (ImGui::Selectable(std::string(option.name).c_str(), option.value == current)) {
                        setEnumValue(field, value, option.value);
                        changed = true;
                    }
                }
                ImGui::EndCombo();
            }
            break;
        }
        case ecs::FieldType::Entity: {
            const ecs::Entity entity = as<ecs::Entity>(value);
            ImGui::TextUnformatted(entity.isNull() ? "None" : std::format("{}", entity).c_str());
            break;
        }
    }
    ImGui::PopID();
    return changed;
}

void InspectorPanel::draw(EditorContext& context) {
    Document& document = context.document;
    const std::vector<ecs::Entity> selected = document.selectedEntities();
    if (selected.empty()) {
        ImGui::TextDisabled("Nothing is selected.");
        return;
    }
    if (selected.size() > 1) {
        ImGui::TextDisabled("%s", std::format("{} entities are selected.", selected.size()).c_str());
        return;
    }
    const ecs::Entity entity = selected.front();
    const u64 id = document.idOf(entity);
    if (m_nameOf != id || !ImGui::IsAnyItemActive()) {
        const scene::Name* name = document.world().tryGet<scene::Name>(entity);
        m_name = name != nullptr ? name->value : std::string();
        m_nameOf = id;
    }
    ImGui::SetNextItemWidth(-1.0F);
    if (detail::inputText("##name", m_name, "Name", ImGuiInputTextFlags_EnterReturnsTrue) ||
        ImGui::IsItemDeactivatedAfterEdit()) {
        static_cast<void>(rename(document, entity, m_name));
    }
    drawAddComponent(context, entity);
    ImGui::Separator();
    drawComponents(context, entity);
}

void InspectorPanel::drawAddComponent(EditorContext& context, ecs::Entity entity) {
    Document& document = context.document;
    if (ImGui::Button("Add component", {-1.0F, 0.0F})) {
        m_componentSearch.clear();
        ImGui::OpenPopup("##add");
    }
    if (!ImGui::BeginPopup("##add")) {
        return;
    }
    if (ImGui::IsWindowAppearing()) {
        ImGui::SetKeyboardFocusHere();
    }
    detail::inputText("##search", m_componentSearch, "Search components");
    for (const scene::SceneSchema::Entry& entry : document.schema().entries()) {
        if (entry.has(document.world(), entity) || entry.name == "StableId" || entry.name == "Parent") {
            continue;
        }
        const std::string name(entry.name);
        if (!m_componentSearch.empty() && name.find(m_componentSearch) == std::string::npos) {
            continue;
        }
        if (ImGui::Selectable(name.c_str())) {
            static_cast<void>(addComponent(document, entity, entry.name));
            ImGui::CloseCurrentPopup();
        }
    }
    ImGui::EndPopup();
}

void InspectorPanel::drawComponents(EditorContext& context, ecs::Entity entity) {
    Document& document = context.document;
    ecs::World& world = document.world();
    const u64 id = document.idOf(entity);
    for (const scene::SceneSchema::Entry& entry : document.schema().entries()) {
        // The name is above, the parent is set in the outliner, and the stable id is the file's.
        if (!entry.has(world, entity) || entry.name == "Name" || entry.name == "StableId" ||
            entry.name == "Parent") {
            continue;
        }
        const std::string name(entry.name);
        ImGui::PushID(name.c_str());
        ImGui::PushStyleColor(ImGuiCol_Header, detail::toImGui(context.theme.colors.bar));
        const bool open = ImGui::CollapsingHeader(name.c_str(), ImGuiTreeNodeFlags_DefaultOpen |
                                                                    ImGuiTreeNodeFlags_AllowOverlap);
        ImGui::PopStyleColor();
        ImGui::SameLine(ImGui::GetContentRegionMax().x - ImGui::GetFrameHeight());
        if (ImGui::SmallButton("x")) {
            static_cast<void>(removeComponent(document, entity, entry.name));
            ImGui::PopID();
            return; // the components changed under the loop
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", std::format("Remove {}", name).c_str());
        }
        if (open) {
            const void* memory = entry.get(world, entity);
            if (memory == nullptr || entry.meta == nullptr || entry.meta->fields.empty()) {
                ImGui::TextDisabled("No fields to edit here.");
            } else {
                for (const ecs::FieldDescriptor& field : entry.meta->fields) {
                    FieldValue value;
                    value.read(field, memory);
                    if (fieldWidget(field, field.name, value, context.theme)) {
                        const std::array touched{entity};
                        const auto write = [&](ecs::World& edited) -> Result<void> {
                            void* target = entry.get(edited, entity);
                            TESERRA_ASSERT(target != nullptr, "Editing {} of an entity without it", name);
                            value.write(field, target);
                            return {};
                        };
                        static_cast<void>(
                            document.change(std::format("Edit {} {}", name, field.name), touched, write,
                                            ChangeOptions{.mergeKey = gestureKey(id, name, field.name)}));
                    }
                }
            }
        }
        ImGui::PopID();
    }
}

} // namespace teserra::editor
