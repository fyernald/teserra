#pragma once

// The outliner (docs/architecture/editor.md#outliner, #1022): the entities of the scene as a tree (UiTree),
// with their names and kinds, a search, selection with Ctrl and Shift, parents changed by dragging a row onto
// another, and a menu on a right click. The rows come from outlinerRows(), which needs no window, so what the
// tree shows is tested on its own.

#include <teserra/core/types.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/ecs/events.hpp>
#include <teserra/editor/panel.hpp>
#include <teserra/editor/theme.hpp>

#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace teserra::scene {
class Scene;
} // namespace teserra::scene

namespace teserra::editor {

/// One row of the outliner.
struct OutlinerRow {
    /// The entity.
    ecs::Entity entity{};
    /// Its stable id.
    u64 id = 0;
    /// The stable id of its parent; 0 for an entity at the top of the scene.
    u64 parent = 0;
    /// Its name, or "Entity" and its id for one without a Name.
    std::string name;
    /// What kind of entity it is, as the second column shows it: "Camera", "Sprite", "Tilemap".
    std::string kind;
    /// How deep in the hierarchy: 0 for an entity at the top of the scene.
    u32 depth = 0;
    /// Whether it has children, so the row can be opened.
    bool hasChildren = false;
    /// Whether the row is shown only because a child matches the search.
    bool context = false;
};

/// What kind of entity `entity` is, from the components it has: a camera, a sprite, a tilemap, a light, a
/// sound, a text, a prefab instance; otherwise the first component of the schema that is not one of the
/// common ones (Name, Transform, Parent), or "Entity".
[[nodiscard]] std::string entityKind(Document& document, ecs::Entity entity);
/// The icon of a kind of entity, as entityKind() names it: a camera, a sprite, a folder for a group.
[[nodiscard]] Icon kindIcon(std::string_view kind) noexcept;
/// The icon of a component, by its name in the scene schema: that of the kind it makes an entity, or a
/// component's for the others.
[[nodiscard]] Icon componentIcon(std::string_view component) noexcept;

/// How many entities the outliner lists without a search: those with a stable id that are not parts of a
/// prefab, as outlinerRows() lists them.
[[nodiscard]] usize outlinerEntityCount(Document& document);

/// The rows of the outliner: the entities of the scene with a stable id, each parent before its children in
/// the order they were attached, the top ones by id. The children of an id in `collapsed` are left out. With
/// a `search`, only the entities whose name or kind contains it (any case) are listed, with the parents that
/// lead to them, which are marked `context` and shown open.
[[nodiscard]] std::vector<OutlinerRow> outlinerRows(Document& document, std::string_view search = {},
                                                    const std::unordered_set<u64>& collapsed = {});

/// The outliner panel.
class OutlinerPanel final : public Panel {
public:
    [[nodiscard]] std::string_view title() const noexcept override { return "Outliner"; }
    [[nodiscard]] DockArea area() const noexcept override { return DockArea::LeftTop; }
    void build(EditorContext& context, ecs::Entity root) override;
    void update(EditorContext& context) override;

    /// The tree of rows, a UiTree.
    [[nodiscard]] ecs::Entity tree() const noexcept { return m_tree; }
    /// The text under the rows that says how many entities there are and how many are selected.
    [[nodiscard]] ecs::Entity countText() const noexcept { return m_count; }
    /// The search field.
    [[nodiscard]] ecs::Entity searchField() const noexcept { return m_search; }
    /// The menu a right click on a row opens.
    [[nodiscard]] ecs::Entity rowMenu() const noexcept { return m_menu; }
    /// The row of the entity `id`, or null when it is not shown.
    [[nodiscard]] ecs::Entity rowEntity(u64 id) const noexcept;
    /// The arrow that opens and closes the row of the entity `id`, or null when it is not shown.
    [[nodiscard]] ecs::Entity rowArrow(u64 id) const noexcept;
    /// The field over a row's name while its new name is typed in it: after a double click on the row, F2
    /// with one entity selected, or Rename in its menu. Enter or a click elsewhere keeps the name, Escape the
    /// old one. Null while no name is typed.
    [[nodiscard]] ecs::Entity renameField() const noexcept { return m_renameField; }
    /// Item `index` of a row's menu: Create child, Duplicate, Rename, Delete; null past the last one.
    [[nodiscard]] ecs::Entity menuItem(usize index) const noexcept {
        return index < m_menuItems.size() ? m_menuItems[index] : ecs::Entity{};
    }

private:
    // A row shown, with the parts that change and what they show.
    struct Row {
        u64 id = 0;
        ecs::Entity entity{};
        ecs::Entity arrow{};
        ecs::Entity icon{};
        ecs::Entity name{};
        ecs::Entity kind{};
        Icon shownIcon = Icon::None;
        std::string shownName;
        std::string shownKind;
        bool shownContext = false;
    };

    // Brings the rows in line with the document and the search: a row for each entity listed, kept from one
    // change to the next, made for a new entity and destroyed for one that went; only what changed is set.
    void syncRows(EditorContext& context);
    // A new row for `found`, at the end of the tree.
    [[nodiscard]] Row makeRow(EditorContext& context, const OutlinerRow& found);
    // Sets what `row` shows to `found`.
    void showRow(EditorContext& context, Row& row, const OutlinerRow& found) const;
    // Puts a field over the name of the entity `id`'s row, to type its new name in.
    void startRename(EditorContext& context, u64 id);
    // Ends the typing of a name on Enter, Escape or a click elsewhere.
    void updateRename(EditorContext& context);
    // Takes the field away; with `keep`, the name typed is an edit of the document.
    void finishRename(EditorContext& context, bool keep);

    scene::Scene* m_window = nullptr;
    ecs::Entity m_search{};
    ecs::Entity m_add{};
    ecs::Entity m_tree{};
    ecs::Entity m_count{};
    usize m_entityCount = 0;
    std::pair<usize, usize> m_shownCount{~usize{0}, ~usize{0}}; // the entities and the selected shown
    ecs::Entity m_menu{};
    std::vector<ecs::Entity> m_menuItems;
    std::vector<Row> m_rows;
    std::unordered_set<u64> m_collapsed;
    u64 m_shownRevision = ~0ULL;
    std::string m_shownSearch;
    ecs::EventCursor m_selectedCursor;
    ecs::EventCursor m_droppedCursor;
    ecs::EventCursor m_chosenCursor;
    ecs::EventCursor m_clickCursor;
    ecs::EventCursor m_submittedCursor;
    u64 m_renaming = 0;
    ecs::Entity m_renameField{};
};

} // namespace teserra::editor
