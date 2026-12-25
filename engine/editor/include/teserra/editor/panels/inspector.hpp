#pragma once

// The inspector (docs/architecture/editor.md#inspector, #1022): the name and the components of the selected
// entity, every described field edited by its type, components added and taken off. Each change is an edit of
// the document; dragging a value is one edit until the mouse is let go.

#include <teserra/core/types.hpp>
#include <teserra/ecs/component_meta.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/editor/panel.hpp>

#include <array>
#include <cstddef>
#include <string>
#include <string_view>

namespace teserra::editor {

/// A copy of the value of one field, which a widget edits before it is written back.
struct FieldValue {
    /// The bytes of a field of any type but a string: the largest, a Vec4, a Quat or a Rect, takes 16.
    alignas(16) std::array<std::byte, 16> bytes{};
    /// The text of a FieldType::String field.
    std::string text;

    /// Copies the field `field` of the component at `component`.
    void read(const ecs::FieldDescriptor& field, const void* component);
    /// Writes the copy to the field `field` of the component at `component`.
    void write(const ecs::FieldDescriptor& field, void* component) const;
};

/// Draws the widget of one field, labeled `label`, for the copy `value`; whether the user changed it. A
/// number is dragged or typed, a vector has one box for each axis in the axis colors of `theme`, a rotation
/// is in degrees, a color has a picker, an enumeration a list of its names. An entity field is shown, not
/// edited.
bool fieldWidget(const ecs::FieldDescriptor& field, std::string_view label, FieldValue& value,
                 const Theme& theme);

/// The inspector panel.
class InspectorPanel final : public Panel {
public:
    [[nodiscard]] std::string_view title() const noexcept override { return "Inspector"; }
    [[nodiscard]] DockArea area() const noexcept override { return DockArea::Right; }
    void draw(EditorContext& context) override;

private:
    void drawComponents(EditorContext& context, ecs::Entity entity);
    void drawAddComponent(EditorContext& context, ecs::Entity entity);

    std::string m_name;
    u64 m_nameOf = 0;
    std::string m_componentSearch;
};

} // namespace teserra::editor
