#include <teserra/editor/panels/outliner.hpp>

#include <teserra/editor/actions.hpp>
#include <teserra/editor/document.hpp>
#include <teserra/editor/edits.hpp>
#include <teserra/editor/theme.hpp>
#include <teserra/editor/ui_builder.hpp>
#include <teserra/platform/input.hpp>
#include <teserra/scene/hierarchy.hpp>
#include <teserra/scene/name.hpp>
#include <teserra/scene/prefab.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/scene_file.hpp>
#include <teserra/scene/text.hpp>
#include <teserra/scene/ui.hpp>
#include <teserra/scene/ui_theme.hpp>
#include <teserra/scene/ui_widgets.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <format>
#include <unordered_map>
#include <utility>

namespace teserra::editor {

namespace {

// The kinds an entity is shown as, by the component that makes it one, first match wins.
struct KindOf {
    std::string_view component;
    std::string_view kind;
    Icon icon;
};
constexpr std::array kKinds{
    KindOf{"Camera", "Camera", Icon::Camera},         KindOf{"Tilemap", "Tilemap", Icon::Tilemap},
    KindOf{"SpriteRenderer", "Sprite", Icon::Sprite}, KindOf{"Text", "Text", Icon::Text},
    KindOf{"PointLight2D", "Light", Icon::Light},     KindOf{"SpotLight2D", "Light", Icon::Light},
    KindOf{"AudioSource", "Sound", Icon::Sound},      KindOf{"ParticleEmitter", "Particles", Icon::Particles},
    KindOf{"UiRect", "Game UI", Icon::Interface},     KindOf{"RigidBody2D", "Body", Icon::Body},
    KindOf{"Collider2D", "Collider", Icon::Collider},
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
bool addRows(Document& document, ecs::Entity entity, u64 parent, u32 depth, std::string_view search,
             const std::unordered_set<u64>& collapsed, std::vector<OutlinerRow>& rows) {
    const u64 id = document.idOf(entity);
    OutlinerRow row{.entity = entity,
                    .id = id,
                    .parent = parent,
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
            below = addRows(document, child, id, depth + 1, search, collapsed, rows) || below;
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

Icon kindIcon(std::string_view kind) noexcept {
    if (kind == "Prefab") {
        return Icon::Prefab;
    }
    const auto found = std::ranges::find(kKinds, kind, &KindOf::kind);
    return found != kKinds.end() ? found->icon : Icon::Entity;
}

Icon componentIcon(std::string_view component) noexcept {
    if (component == "Transform") {
        return Icon::Move;
    }
    const auto found = std::ranges::find(kKinds, component, &KindOf::component);
    return found != kKinds.end() ? found->icon : Icon::Component;
}

usize outlinerEntityCount(Document& document) {
    ecs::World& world = document.world();
    usize count = 0;
    world.forEachEntity([&](ecs::Entity entity) {
        const scene::StableId* id = world.tryGet<scene::StableId>(entity);
        if (id != nullptr && id->value != 0 && !world.has<scene::PrefabPart>(entity)) {
            ++count;
        }
    });
    return count;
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
        addRows(document, entity, 0, 0, search, collapsed, rows);
    }
    return rows;
}

// ---- the panel ------------------------------------------------------------------------------------------

namespace {

// The commands of a row's menu, in its order.
enum class RowCommand : u8 {
    CreateChild,
    Duplicate,
    Rename,
    Delete,
};

} // namespace

void OutlinerPanel::build(EditorContext& context, ecs::Entity root) {
    UiBuilder& ui = context.ui;
    scene::Scene& window = ui.scene();
    const EditorMetrics& metrics = ui.metrics();
    m_window = &window;
    const f32 padding = metrics.padding;
    const ecs::Entity top = ui.row(root, {0.0F, metrics.rowHeight + (2.0F * padding)}, styles::kPanel, 0.0F,
                                   padding, Vec4{padding, padding, padding, padding});
    m_search = ui.textField(top, std::string(), "Search by name or type");
    m_add = ui.iconButton(top, Icon::Add, "Add an entity");

    // The names of the columns over the rows: the name after the arrow and the icon, the kind at the end.
    const ecs::Entity heading = ui.row(root, {0.0F, metrics.rowHeight}, styles::kPanel, 0.0F, 4.0F,
                                       Vec4{padding + 40.0F, 0.0F, padding, 0.0F});
    const ecs::Entity name = ui.text(heading, "Name", styles::kTextMuted);
    window.add<scene::UiLayoutItem>(name, scene::UiLayoutItem{.grow = 1.0F});
    static_cast<void>(ui.text(heading, "Type", styles::kTextMuted, {84.0F, 0.0F}));

    m_tree = ui.scrolling(root, styles::kPanel);
    window.add<scene::UiTree>(m_tree, scene::UiTree{.indent = metrics.indent});
    window.add<scene::UiDropTarget>(m_tree, scene::UiDropTarget{.accepts = scene::kUiTreeRowKind});

    // Under the rows, how many entities the scene has and how many are selected.
    const ecs::Entity footer = ui.row(root, {0.0F, metrics.rowHeight}, styles::kPanel, 0.0F, 4.0F,
                                      Vec4{padding, 0.0F, padding, 0.0F});
    m_count = ui.text(footer, std::string(), styles::kTextMuted);
    window.add<scene::UiLayoutItem>(m_count, scene::UiLayoutItem{.grow = 1.0F});

    // The menu of a row, opened by a right click on it.
    m_menu = window.spawn();
    window.add<scene::UiMenu>(m_menu);
    const ecs::Entity list =
        ui.column({}, Vec2{0.0F}, styles::kMenuList, 0.0F, 0.0F, Vec4{4.0F, 4.0F, 4.0F, 4.0F});
    window.world().get<scene::UiRect>(list) =
        scene::UiRect{.anchorMin = Vec2{0.0F},
                      .anchorMax = Vec2{0.0F},
                      .pivot = Vec2{0.0F, 1.0F},
                      .size = Vec2{metrics.menuWidth * 0.75F, (4.0F * metrics.rowHeight) + 8.0F},
                      .layer = 100,
                      .visible = false,
                      .blocksInput = true};
    window.add<scene::UiMenuList>(list, scene::UiMenuList{.menu = m_menu});
    for (const auto& [command, label] :
         {std::pair{RowCommand::CreateChild, "Create child"}, std::pair{RowCommand::Duplicate, "Duplicate"},
          std::pair{RowCommand::Rename, "Rename"}, std::pair{RowCommand::Delete, "Delete"}}) {
        const ecs::Entity item = ui.row(list, {0.0F, metrics.rowHeight}, styles::kMenuItem, 0.0F, 0.0F,
                                        Vec4{8.0F, 0.0F, 8.0F, 0.0F});
        window.add<scene::UiButton>(item);
        window.add<scene::UiMenuItem>(
            item, scene::UiMenuItem{.menu = m_menu, .command = static_cast<u32>(command)});
        m_menuItems.push_back(item);
        const ecs::Entity words = ui.text(item, label);
        window.add<scene::UiLayoutItem>(words, scene::UiLayoutItem{.grow = 1.0F});
    }

    ecs::World& world = window.world();
    m_selectedCursor = world.resource<ecs::Events<scene::UiTreeSelected>>().latest();
    m_droppedCursor = world.resource<ecs::Events<scene::UiTreeDropped>>().latest();
    m_chosenCursor = world.resource<ecs::Events<scene::UiMenuChosen>>().latest();
    m_clickCursor = world.resource<ecs::Events<scene::UiClicked>>().latest();
    m_submittedCursor = world.resource<ecs::Events<scene::UiTextSubmitted>>().latest();
}

void OutlinerPanel::syncRows(EditorContext& context) {
    scene::Scene& window = context.ui.scene();
    ecs::World& world = window.world();
    const std::string& search = world.get<scene::UiTextInput>(m_search).text;
    // While nothing is searched, which rows are open is the user's, and comes back when a search ends.
    if (m_shownSearch.empty()) {
        for (const Row& row : m_rows) {
            if (world.get<scene::UiTreeRow>(row.entity).expanded) {
                m_collapsed.erase(row.id);
            } else {
                m_collapsed.insert(row.id);
            }
        }
    }
    const bool searchChanged = search != m_shownSearch;
    const std::vector<OutlinerRow> listed = outlinerRows(context.document, search);
    m_entityCount = search.empty() ? listed.size() : outlinerEntityCount(context.document);

    std::unordered_map<u64, usize> shown;
    shown.reserve(m_rows.size());
    for (usize index = 0; index < m_rows.size(); ++index) {
        shown.emplace(m_rows[index].id, index);
    }
    std::vector<Row> rows;
    rows.reserve(listed.size());
    for (const OutlinerRow& found : listed) {
        const auto kept = shown.find(found.id);
        if (kept == shown.end()) {
            rows.push_back(makeRow(context, found));
            continue;
        }
        Row row = std::move(m_rows[kept->second]);
        m_rows[kept->second].entity = {}; // taken
        scene::UiTreeRow& tree = world.get<scene::UiTreeRow>(row.entity);
        tree.parent = found.parent;
        if (searchChanged) {
            tree.expanded = !search.empty() || !m_collapsed.contains(found.id);
        }
        showRow(context, row, found);
        rows.push_back(std::move(row));
    }
    // The rows of entities no longer listed go, with their children (in the transform system).
    for (const Row& row : m_rows) {
        if (!row.entity.isNull()) {
            world.destroy(row.entity);
        }
    }
    // The tree lists its rows in the order of its children: from the first row out of place, they are
    // attached again in the order of the list, so a new row lands where its entity is.
    usize inPlace = 0;
    if (const scene::Children* children = world.tryGet<scene::Children>(m_tree)) {
        for (const ecs::Entity child : children->entities) {
            if (!world.isAlive(child) || !world.has<scene::UiTreeRow>(child)) {
                continue;
            }
            if (inPlace == rows.size() || rows[inPlace].entity != child) {
                break;
            }
            ++inPlace;
        }
    }
    for (usize index = inPlace; index < rows.size(); ++index) {
        scene::removeParent(world, rows[index].entity);
        scene::setParent(world, rows[index].entity, m_tree);
    }
    m_rows = std::move(rows);
    m_shownRevision = context.document.revision();
    m_shownSearch = search;
}

OutlinerPanel::Row OutlinerPanel::makeRow(EditorContext& context, const OutlinerRow& found) {
    UiBuilder& ui = context.ui;
    scene::Scene& window = ui.scene();
    ecs::World& world = window.world();
    const EditorMetrics& metrics = ui.metrics();
    const std::string& search = world.get<scene::UiTextInput>(m_search).text;
    Row row;
    row.id = found.id;
    row.entity = ui.row(m_tree, {0.0F, metrics.rowHeight}, styles::kRow, 0.0F, 4.0F);
    window.add<scene::UiButton>(row.entity);
    window.add<scene::UiToggle>(row.entity);
    window.add<scene::UiTreeRow>(
        row.entity, scene::UiTreeRow{.tree = m_tree,
                                     .id = found.id,
                                     .parent = found.parent,
                                     .expanded = !m_collapsed.contains(found.id) || !search.empty()});
    window.add<scene::UiDraggable>(row.entity, scene::UiDraggable{.kinds = scene::kUiTreeRowKind});
    window.add<scene::UiDropTarget>(row.entity, scene::UiDropTarget{.accepts = scene::kUiTreeRowKind});
    window.add<scene::UiContextMenu>(row.entity, scene::UiContextMenu{.menu = m_menu});
    world.get<scene::UiRect>(row.entity).blocksInput = true;
    // The arrow hides on a row without children, and its place stays, so the rows of one depth line up.
    const ecs::Entity arrowPlace = ui.space(row.entity, {18.0F, 0.0F});
    row.arrow = ui.button(arrowPlace, std::string(iconText(Icon::Collapsed)), styles::kArrow);
    world.get<scene::UiRect>(row.arrow) = scene::UiRect::filled();
    world.get<scene::Text>(row.arrow).size = metrics.iconSize;
    window.add<scene::UiToggle>(row.arrow);
    window.add<scene::UiTreeArrow>(row.arrow, scene::UiTreeArrow{.row = row.entity});
    row.icon = ui.icon(row.entity, Icon::None, styles::kIconMuted, {18.0F, 0.0F});
    row.name = ui.text(row.entity, std::string(), styles::kText);
    window.add<scene::UiLayoutItem>(row.name, scene::UiLayoutItem{.grow = 1.0F});
    row.kind = ui.text(row.entity, std::string(), styles::kTextMuted, {84.0F, 0.0F});
    showRow(context, row, found);
    return row;
}

void OutlinerPanel::showRow(EditorContext& context, Row& row, const OutlinerRow& found) const {
    const UiBuilder& ui = context.ui;
    ecs::World& world = ui.scene().world();
    // An entity with children and nothing of its own is a group, shown as a folder.
    const Icon icon = found.kind == "Entity" && found.hasChildren ? Icon::Folder : kindIcon(found.kind);
    if (icon != row.shownIcon) {
        ui.setText(row.icon, iconText(icon));
        row.shownIcon = icon;
    }
    if (found.name != row.shownName) {
        ui.setText(row.name, found.name);
        row.shownName = found.name;
    }
    if (found.kind != row.shownKind) {
        ui.setText(row.kind, found.kind);
        row.shownKind = found.kind;
    }
    if (found.context != row.shownContext) {
        world.get<scene::UiStyle>(row.name).styleClass =
            std::string(found.context ? styles::kTextMuted : styles::kText);
        row.shownContext = found.context;
    }
}

void OutlinerPanel::startRename(EditorContext& context, u64 id) {
    finishRename(context, true);
    const auto row = std::ranges::find(m_rows, id, &Row::id);
    if (row == m_rows.end()) {
        return;
    }
    UiBuilder& ui = context.ui;
    ecs::World& world = ui.scene().world();
    // A field over the name, which hides under it, with all of the name selected to type over.
    m_renameField = ui.textField(row->name, row->shownName);
    world.get<scene::UiRect>(m_renameField) = scene::UiRect::filled();
    ui.setText(row->name, std::string_view());
    scene::UiTextInput& input = world.get<scene::UiTextInput>(m_renameField);
    input.anchor = 0;
    input.cursor = input.text.size();
    world.resource<scene::UiFocus>().focused = m_renameField;
    m_renaming = id;
    m_submittedCursor = world.resource<ecs::Events<scene::UiTextSubmitted>>().latest();
}

void OutlinerPanel::updateRename(EditorContext& context) {
    if (m_renaming == 0) {
        return;
    }
    ecs::World& world = context.ui.scene().world();
    // Enter or a click elsewhere keeps the name typed, Escape the old one.
    bool submitted = false;
    world.resource<ecs::Events<scene::UiTextSubmitted>>().read(
        m_submittedCursor,
        [&](const scene::UiTextSubmitted& event) { submitted = submitted || event.entity == m_renameField; });
    if (context.input.wasPressed(platform::Key::Escape)) {
        finishRename(context, false);
    } else if (submitted || world.resource<scene::UiFocus>().focused != m_renameField) {
        finishRename(context, true);
    }
}

void OutlinerPanel::finishRename(EditorContext& context, bool keep) {
    if (m_renaming == 0) {
        return;
    }
    UiBuilder& ui = context.ui;
    ecs::World& world = ui.scene().world();
    if (!world.isAlive(m_renameField)) { // gone with its row
        m_renaming = 0;
        m_renameField = {};
        return;
    }
    const std::string typed = world.get<scene::UiTextInput>(m_renameField).text;
    if (ecs::Entity& focused = world.resource<scene::UiFocus>().focused; focused == m_renameField) {
        focused = {};
    }
    world.destroy(m_renameField);
    m_renameField = {};
    const u64 id = std::exchange(m_renaming, 0);
    const auto row = std::ranges::find(m_rows, id, &Row::id);
    if (row == m_rows.end()) {
        return;
    }
    ui.setText(row->name, row->shownName);
    const ecs::Entity entity = context.document.entity(id);
    if (keep && !typed.empty() && typed != row->shownName && !entity.isNull()) {
        static_cast<void>(editor::rename(context.document, entity, typed));
    }
}

ecs::Entity OutlinerPanel::rowEntity(u64 id) const noexcept {
    const auto found = std::ranges::find(m_rows, id, &Row::id);
    return found != m_rows.end() ? found->entity : ecs::Entity{};
}

ecs::Entity OutlinerPanel::rowArrow(u64 id) const noexcept {
    const auto found = std::ranges::find(m_rows, id, &Row::id);
    return found != m_rows.end() ? found->arrow : ecs::Entity{};
}

void OutlinerPanel::update(EditorContext& context) {
    Document& document = context.document;
    ecs::World& world = context.ui.scene().world();

    u64 rename = 0; // the entity whose name is to be typed in its row, after a double click, F2 or the menu
    world.resource<ecs::Events<scene::UiClicked>>().read(m_clickCursor, [&](const scene::UiClicked& click) {
        if (click.entity == m_add) {
            static_cast<void>(context.actions.run("create.entity"));
        } else if (click.count >= 2) {
            if (const auto row = std::ranges::find(m_rows, click.entity, &Row::entity); row != m_rows.end()) {
                rename = row->id;
            }
        }
    });
    // What the user did with the rows: a selection, a row dropped on another, a command of a row's menu.
    world.resource<ecs::Events<scene::UiTreeSelected>>().read(
        m_selectedCursor, [&](const scene::UiTreeSelected& event) {
            if (event.tree == m_tree) {
                document.select(std::span<const u64>(world.get<scene::UiTree>(m_tree).selected));
            }
        });
    world.resource<ecs::Events<scene::UiTreeDropped>>().read(
        m_droppedCursor, [&](const scene::UiTreeDropped& drop) {
            if (drop.tree != m_tree || drop.item == drop.target) {
                return;
            }
            // Into a row makes it the parent; before or after it gives the row's parent; the tree, the top.
            u64 parent = 0;
            if (drop.target != 0) {
                const auto target = std::ranges::find(m_rows, drop.target, &Row::id);
                parent = drop.place == scene::UiTreePlace::Into ? drop.target
                         : target != m_rows.end() ? world.get<scene::UiTreeRow>(target->entity).parent
                                                  : 0;
            }
            const std::array children{document.entity(drop.item)};
            static_cast<void>(
                setParent(document, children, parent != 0 ? document.entity(parent) : ecs::Entity{}));
        });
    world.resource<ecs::Events<scene::UiMenuChosen>>().read(
        m_chosenCursor, [&](const scene::UiMenuChosen& chosen) {
            if (chosen.menu != m_menu) {
                return;
            }
            switch (static_cast<RowCommand>(chosen.command)) {
                case RowCommand::CreateChild:
                    static_cast<void>(context.actions.run("create.entity"));
                    break;
                case RowCommand::Duplicate:
                    static_cast<void>(context.actions.run("edit.duplicate"));
                    break;
                case RowCommand::Rename:
                    if (document.selection().size() == 1) {
                        rename = document.selection().front();
                    }
                    break;
                case RowCommand::Delete:
                    static_cast<void>(context.actions.run("edit.delete"));
                    break;
            }
        });
    // A right click on a row that is not selected selects it alone, so its menu acts on it.
    if (const scene::UiMenu& menu = world.get<scene::UiMenu>(m_menu); menu.open && !menu.source.isNull()) {
        const auto row = std::ranges::find(m_rows, menu.source, &Row::entity);
        if (row != m_rows.end() && !document.isSelected(row->id)) {
            const std::array one{row->id};
            document.select(std::span<const u64>(one));
        }
    }

    // The rows follow the scene: changed where it changed or the search did.
    if (document.revision() != m_shownRevision ||
        world.get<scene::UiTextInput>(m_search).text != m_shownSearch) {
        syncRows(context);
    }
    // F2 renames the one selected entity, unless a text field has the keyboard.
    const ecs::Entity focused = world.resource<scene::UiFocus>().focused;
    if (context.input.wasPressed(platform::Key::F2) && document.selection().size() == 1 &&
        (focused.isNull() || !world.has<scene::UiTextInput>(focused))) {
        rename = document.selection().front();
    }
    updateRename(context);
    if (rename != 0) {
        startRename(context, rename);
    }
    const usize selectedCount = document.selection().size();
    if (m_entityCount != m_shownCount.first || selectedCount != m_shownCount.second) {
        context.ui.setText(m_count, std::format("{} {}, {} selected", m_entityCount,
                                                m_entityCount == 1 ? "entity" : "entities", selectedCount));
        m_shownCount = {m_entityCount, selectedCount};
    }
    // The tree shows the document's selection, whoever changed it.
    std::vector<u64>& selected = world.get<scene::UiTree>(m_tree).selected;
    if (!std::ranges::equal(selected, document.selection())) {
        selected.assign(document.selection().begin(), document.selection().end());
        for (const Row& row : m_rows) {
            world.get<scene::UiToggle>(row.entity).on = document.isSelected(row.id);
        }
    }
    // An open row's arrow points down.
    for (const Row& row : m_rows) {
        const bool open = world.get<scene::UiTreeRow>(row.entity).expanded;
        context.ui.setText(row.arrow, iconText(open ? Icon::Expanded : Icon::Collapsed));
    }
}

} // namespace teserra::editor
