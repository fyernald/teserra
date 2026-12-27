#pragma once

// The inspector (docs/architecture/editor.md#inspector, #1022): the name and the components of the selected
// entity, every described field edited by its type, components added and taken off. Each change is an edit of
// the document; dragging a number is one edit until the mouse is let go. The rows are built once for an
// entity and its components, and their values follow the document every frame, so a field being dragged or
// typed into is never made again under the mouse.

#include <teserra/core/types.hpp>
#include <teserra/ecs/component_meta.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/editor/panel.hpp>
#include <teserra/scene/scene_file.hpp>

#include <array>
#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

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

/// How many numbers the inspector edits a field of `type` as: 1 for a number, 2 to 4 for a vector (a rotation
/// as three angles in degrees, a rect as position and size, a color as red, green, blue and alpha), 0 for a
/// field that is not a number (a bool, a string, an enumeration, an entity).
[[nodiscard]] usize numberParts(ecs::FieldType type) noexcept;
/// Number `part` of `value`, a field of `field`'s type, as numberParts() counts them.
[[nodiscard]] f64 numberPart(const ecs::FieldDescriptor& field, const FieldValue& value, usize part) noexcept;
/// Sets number `part` of `value` to `number`, rounded for a field of whole numbers and kept in its range.
void setNumberPart(const ecs::FieldDescriptor& field, FieldValue& value, usize part, f64 number) noexcept;
/// The value of an enumeration field, widened as its size and sign say.
[[nodiscard]] i64 enumValue(const ecs::FieldDescriptor& field, const FieldValue& value) noexcept;
/// Sets the value of an enumeration field.
void setEnumValue(const ecs::FieldDescriptor& field, FieldValue& value, i64 number) noexcept;

/// The words a field is labeled with for the name of its member: the first letter big and a space before each
/// word inside, so "flickerRate" shows as "Flicker rate" and "ySortLayers" as "Y sort layers".
[[nodiscard]] std::string fieldLabel(std::string_view member);
/// The words a component is titled with for its name: a space before each word and each number inside, the
/// letters as they are, so "SpriteRenderer" shows as "Sprite Renderer" and "PointLight2D" as "Point Light
/// 2D".
[[nodiscard]] std::string componentLabel(std::string_view component);

/// What an inspector shows: the selection's components, as the Inspector tab does, or those of another
/// entity, as the Camera tab shows the scene's camera.
struct InspectorOptions {
    /// The title of its tab.
    std::string title = "Inspector";
    /// Where the default layout docks it.
    DockArea area = DockArea::Right;
    /// The entities it shows, of the document: one is edited, several are counted. Empty shows the selection.
    std::function<std::vector<ecs::Entity>(Document&)> entities{};
    /// The components it shows and offers to add, by name; empty is every component of the schema but the
    /// name, the parent and the stable id.
    std::vector<std::string> components{};
    /// Whether the entity's name is shown and edited above its components.
    bool showName = true;
    /// What it says when there is no entity to show.
    std::string nothing = "Nothing is selected.";
};

/// The inspector panel.
class InspectorPanel final : public Panel {
public:
    /// The Inspector tab: the selected entity.
    InspectorPanel() = default;
    /// An inspector of what `options` say.
    explicit InspectorPanel(InspectorOptions options)
        : m_options(std::move(options)) {}

    [[nodiscard]] std::string_view title() const noexcept override { return m_options.title; }
    [[nodiscard]] DockArea area() const noexcept override { return m_options.area; }
    void build(EditorContext& context, ecs::Entity root) override;
    void update(EditorContext& context) override;

    /// The field of the entity's name; null while nothing or several entities are selected.
    [[nodiscard]] ecs::Entity nameField() const noexcept { return m_name; }
    /// The widget of part `part` of field `field` of component `component`: a number field, a toggle, a text
    /// field or a dropdown. Null when it is not shown.
    [[nodiscard]] ecs::Entity widget(std::string_view component, std::string_view field,
                                     usize part = 0) const;
    /// The field of the asset member `member` of component `component` (a member that its codec holds, such
    /// as a sprite's texture): the asset's path, where a tile of the assets is dropped to set it. Null when
    /// it is not shown.
    [[nodiscard]] ecs::Entity assetField(std::string_view component, std::string_view member) const;
    /// The header of component `component`, which a click folds and unfolds; null when it is not shown.
    [[nodiscard]] ecs::Entity header(std::string_view component) const;
    /// The column of the fields of component `component`, hidden while the component is folded; null when it
    /// is not shown.
    [[nodiscard]] ecs::Entity fieldsOf(std::string_view component) const;
    /// The button that takes component `component` off; null when it is not shown.
    [[nodiscard]] ecs::Entity removeButton(std::string_view component) const;
    /// The menu of the components that can be added, a UiMenu.
    [[nodiscard]] ecs::Entity addMenu() const noexcept { return m_addTitle; }
    /// The item of the add menu that adds `component`; null when it is not offered.
    [[nodiscard]] ecs::Entity addItem(std::string_view component) const;

private:
    // One widget of a field: which component and field it edits, and which of its numbers.
    struct Widget {
        ecs::Entity entity{};
        std::string component;
        const ecs::FieldDescriptor* field = nullptr;
        usize part = 0;
    };
    // A member that a codec holds as an asset, where a dragged asset is dropped.
    struct AssetField {
        ecs::Entity entity{};
        ecs::Entity path{}; // the words of the path, in the field
        std::string component;
        std::string member;
        std::string files; // the extensions it takes, "png tsheet"
    };
    struct Section {
        std::string component;
        ecs::Entity header{};
        ecs::Entity arrow{};
        ecs::Entity fields{};
        ecs::Entity remove{};
    };

    // Makes the rows of `entity` again: its name, its components and their fields.
    void rebuild(EditorContext& context, ecs::Entity entity);
    void buildField(EditorContext& context, ecs::Entity parent, const std::string& component,
                    const ecs::FieldDescriptor& field);
    void buildAssetField(EditorContext& context, ecs::Entity parent, const std::string& component,
                         const scene::SceneMemberInfo& member);
    // Sets the asset field under a tile of the assets that was dropped on it.
    void dropAsset(EditorContext& context);
    void rebuildAddMenu(EditorContext& context, ecs::Entity entity);
    // Writes `value` to the field of `widget` on the shown entity, as an edit of the document.
    void edit(EditorContext& context, const Widget& widget, const FieldValue& value, bool merge);
    // Shows the document's values in the widgets that the user is not using.
    void refresh(EditorContext& context);
    // Shows the entity `id`, whose components are those shown, in the rows there are.
    void showEntity(EditorContext& context, u64 id);
    [[nodiscard]] const Widget* find(ecs::Entity entity) const noexcept;
    // The entities to show this frame: InspectorOptions::entities, else the selection.
    [[nodiscard]] std::vector<ecs::Entity> shownEntities(Document& document) const;
    // Whether `component` is shown and offered by this inspector.
    [[nodiscard]] bool shows(std::string_view component) const noexcept;
    // The components of `entity` this inspector shows, in the schema's order.
    [[nodiscard]] std::vector<std::string> componentsOf(Document& document, ecs::Entity entity) const;
    // Folds or unfolds `section`, which stays so for the next entity shown.
    void fold(EditorContext& context, const Section& section, bool folded);

    InspectorOptions m_options{};
    ecs::Entity m_root{};
    ecs::Entity m_body{};
    ecs::Entity m_message{};
    ecs::Entity m_name{};
    ecs::Entity m_addTitle{};
    ecs::Entity m_addList{};
    std::vector<std::pair<std::string, ecs::Entity>> m_addItems;
    std::vector<Widget> m_widgets;
    std::vector<AssetField> m_assetFields;
    std::vector<Section> m_sections;
    // Each enumeration's field and the list it opens, which hangs under it.
    std::vector<std::pair<ecs::Entity, ecs::Entity>> m_popups;
    u64 m_shownId = 0;
    std::vector<std::string> m_shownComponents;
    std::vector<std::string> m_folded; // the components the user folded, kept for every entity
    usize m_shownSelection = 0;
    bool m_dragging = false;
    ecs::Entity m_focused{};
    ecs::EventCursor m_valueCursor;
    ecs::EventCursor m_toggleCursor;
    ecs::EventCursor m_submitCursor;
    ecs::EventCursor m_dropdownCursor;
    ecs::EventCursor m_clickCursor;
    ecs::EventCursor m_chosenCursor;
    ecs::EventCursor m_dropCursor;
};

} // namespace teserra::editor
