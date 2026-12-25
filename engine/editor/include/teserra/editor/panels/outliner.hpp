#pragma once

// The outliner (docs/architecture/editor.md#outliner, #1022): the entities of the scene as a tree, with their
// names and kinds, a search, selection, and parents changed by dragging a row onto another. The rows come
// from outlinerRows(), which needs no ImGui, so what the tree shows is tested without a window.

#include <teserra/core/types.hpp>
#include <teserra/ecs/entity.hpp>
#include <teserra/editor/panel.hpp>

#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace teserra::editor {

/// One row of the outliner.
struct OutlinerRow {
    /// The entity.
    ecs::Entity entity{};
    /// Its stable id.
    u64 id = 0;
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
    void draw(EditorContext& context) override;

private:
    std::string m_search;
    std::unordered_set<u64> m_collapsed;
    u64 m_renaming = 0;
    std::string m_rename;
};

} // namespace teserra::editor
